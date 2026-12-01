import Foundation

actor WorkerFixture {
    private var value = Data(#"{"metrics":{"worker":{"cpu":1}},"slots":{},"workers":[{"id":"worker"}]}"#.utf8)
    private var samples = 0
    private var fail = false
    func sample() throws -> Data {
        samples += 1
        if fail { throw CocoaError(.fileReadUnknown) }
        return value
    }
    func update(_ data: Data) { value = data }
    func count() -> Int { samples }
    func reject() { fail = true }
}

actor WorkerSessionFixture {
    var allowed = true
    var frames: [String] = []
    var failWrite = false
    func authorize() throws { if !allowed { throw CocoaError(.userCancelled) } }
    func write(_ frame: String) throws {
        if failWrite { throw CocoaError(.fileWriteUnknown) }
        frames.append(frame)
        allowed = false
    }
    func sent() -> [String] { frames }
    func disconnect() { failWrite = true }
}

actor HangingWorkerWriter {
    private var pending: CheckedContinuation<Void, Error>?
    private var aborts = 0
    func write(_ frame: String) async throws {
        try await withCheckedThrowingContinuation { pending = $0 }
    }
    func abort(_ error: Error) {
        aborts += 1
        pending?.resume(throwing: error)
        pending = nil
    }
    func abortCount() -> Int { aborts }
}

actor TenantWorkerSessionFixture {
    enum Failure: Error { case disabled, expired }
    private let failure: Failure
    private var active = true
    private var expireTime = Date.distantFuture
    private var frameCount = 0
    init(failure: Failure) { self.failure = failure }
    func authorize() throws {
        if !active { throw Failure.disabled }
        if expireTime < Date() { throw Failure.expired }
    }
    func write(_ frame: String) {
        frameCount += 1
        if failure == .disabled { active = false }
        else { expireTime = .distantPast }
    }
    func sent() -> Int { frameCount }
}

@main struct WorkerStreamChecks {
    static func main() async throws {
        let firstCluster = Data(#"{"metrics":{"worker":{"cpu":1}},"slots":{},"workers":[{"id":"worker"}]}"#.utf8)
        let secondCluster = Data(#"{"metrics":{"worker":{"cpu":2}},"slots":{},"workers":[{"id":"worker"}]}"#.utf8)
        let snapshot = WorkerStreamFrame.encode(cluster: firstCluster, previous: nil)
        precondition(snapshot.hasPrefix("event: snapshot\n"))
        let payload = snapshot.components(separatedBy: "data: ")[1].trimmingCharacters(in: .whitespacesAndNewlines)
        let decoded = try JSONSerialization.jsonObject(with: Data(payload.utf8)) as! [String: Any]
        precondition(Set(decoded.keys) == ["cluster"])
        precondition(WorkerStreamFrame.encode(cluster: secondCluster, previous: firstCluster).hasPrefix("event: patch\n"))
        precondition(WorkerStreamFrame.encode(cluster: firstCluster, previous: firstCluster) == ": heartbeat\n\n")

        let fixture = WorkerFixture()
        let feed = WorkerStreamFeed(sample: { try await fixture.sample() }, sleep: { try await Task.sleep(nanoseconds: 30_000_000) })
        let first = await feed.subscribe(), second = await feed.subscribe()
        var firstReader = first.stream.makeAsyncIterator(), secondReader = second.stream.makeAsyncIterator()
        let initial = try await firstReader.next(), sharedInitial = try await secondReader.next()
        precondition(initial == firstCluster && sharedInitial == firstCluster)
        let initialSamples = await fixture.count()
        precondition(initialSamples == 1, "subscribers share one sampler")

        await fixture.update(secondCluster)
        let patch = try await firstReader.next()
        precondition(patch == secondCluster)
        try await Task.sleep(nanoseconds: 80_000_000)
        let slowClientLatest = try await secondReader.next()
        precondition(slowClientLatest == secondCluster, "slow consumers retain a complete current cluster")
        await feed.unsubscribe(first.id)
        await feed.unsubscribe(second.id)
        let count = await fixture.count()
        try await Task.sleep(nanoseconds: 70_000_000)
        let stoppedCount = await fixture.count()
        precondition(count == stoppedCount, "last disconnect stops sampling")
        let reconnect = await feed.subscribe()
        var reconnectReader = reconnect.stream.makeAsyncIterator()
        let resync = try await reconnectReader.next()
        precondition(resync == secondCluster)
        precondition(WorkerStreamFrame.encode(cluster: resync!, previous: nil).hasPrefix("event: snapshot\n"))
        await fixture.reject()
        do {
            _ = try await reconnectReader.next()
            preconditionFailure("sampling failure must end the stream")
        } catch {}
        await feed.stop()
        let closed = await feed.subscribe()
        var closedReader = closed.stream.makeAsyncIterator()
        let closedValue = try await closedReader.next()
        precondition(closedValue == nil)
        let activeFixture = WorkerFixture()
        let activeFeed = WorkerStreamFeed(sample: { try await activeFixture.sample() }, sleep: { try await Task.sleep(nanoseconds: 20_000_000) })
        let session = WorkerSessionFixture()
        do {
            try await WorkerStreamSession.run(feed: activeFeed, authorize: { try await session.authorize() }, write: { try await session.write($0) }, abort: { _ in })
            preconditionFailure("revoked session must close")
        } catch {}
        let frames = await session.sent()
        precondition(frames.count == 1 && frames[0].hasPrefix("event: snapshot\n"), "no heartbeat or metric may escape after revocation")
        let beforePause = await activeFixture.count()
        try await Task.sleep(nanoseconds: 60_000_000)
        let afterPause = await activeFixture.count()
        precondition(beforePause == afterPause, "revocation releases the final subscription")
        let disconnected = WorkerSessionFixture()
        await disconnected.disconnect()
        do {
            try await WorkerStreamSession.run(feed: activeFeed, authorize: { try await disconnected.authorize() }, write: { try await disconnected.write($0) }, abort: { _ in })
            preconditionFailure("writer failure must close")
        } catch {}
        let beforeDisconnect = await activeFixture.count()
        try await Task.sleep(nanoseconds: 60_000_000)
        let afterDisconnect = await activeFixture.count()
        precondition(beforeDisconnect == afterDisconnect)
        let blocked = HangingWorkerWriter()
        do {
            try await WorkerStreamSession.run(feed: activeFeed, authorize: {}, write: { try await blocked.write($0) }, abort: { error in Task { await blocked.abort(error) } }, writeTimeoutNanoseconds: 20_000_000)
            preconditionFailure("hung network writer must reach its deadline")
        } catch WorkerStreamError.writeTimeout {} catch { preconditionFailure("unexpected deadline error") }
        try await Task.sleep(nanoseconds: 60_000_000)
        let aborted = await blocked.abortCount()
        precondition(aborted == 1, "timeout must abort the actual writer, not only cancel its waiting task")
        let afterTimeout = await activeFixture.count()
        try await Task.sleep(nanoseconds: 60_000_000)
        let afterTimeoutPause = await activeFixture.count()
        precondition(afterTimeout == afterTimeoutPause, "hung writer must release the sampler")
        for failure in [TenantWorkerSessionFixture.Failure.disabled, .expired] {
            let tenant = TenantWorkerSessionFixture(failure: failure)
            do {
                try await WorkerStreamSession.run(feed: activeFeed, authorize: { try await tenant.authorize() }, write: { await tenant.write($0) }, abort: { _ in })
                preconditionFailure("invalid tenant must close the stream while the user session remains valid")
            } catch let cause as TenantWorkerSessionFixture.Failure { precondition(cause == failure) }
            let sent = await tenant.sent()
            precondition(sent == 1, "tenant invalidation prevents subsequent data and heartbeat frames")
        }
        await activeFeed.stop()
        print("Swift worker stream frame/shared sampler/reconnect/cleanup checks passed")
    }
}

