import Foundation

enum WorkerStreamError: Error {
    case writeTimeout
}

enum WorkerStreamSession {
    static func run(feed: WorkerStreamFeed, authorize: @Sendable () async throws -> Void, write: @escaping @Sendable (String) async throws -> Void, abort: @escaping @Sendable (Error) -> Void, writeTimeoutNanoseconds: UInt64 = 30_000_000_000) async throws {
        let subscription = await feed.subscribe()
        var previous: Data?
        do {
            for try await cluster in subscription.stream {
                try Task.checkCancellation()
                try await authorize()
                let frame = WorkerStreamFrame.encode(cluster: cluster, previous: previous)
                try await WorkerStreamWriteDeadline.run(timeoutNanoseconds: writeTimeoutNanoseconds, abort: abort) { try await write(frame) }
                previous = cluster
            }
            await feed.unsubscribe(subscription.id)
        } catch {
            await feed.unsubscribe(subscription.id)
            throw error
        }
    }
}

final class WorkerStreamWriteDeadline: @unchecked Sendable {
    private let lock = NSLock()
    private var completed = false
    private var continuation: CheckedContinuation<Void, Error>?
    private var tasks: [Task<Void, Never>] = []
    private let abort: @Sendable (Error) -> Void

    private init(continuation: CheckedContinuation<Void, Error>, abort: @escaping @Sendable (Error) -> Void) {
        self.continuation = continuation
        self.abort = abort
    }

    static func run(timeoutNanoseconds: UInt64, abort: @escaping @Sendable (Error) -> Void, write: @escaping @Sendable () async throws -> Void) async throws {
        try await withCheckedThrowingContinuation { continuation in
            let state = WorkerStreamWriteDeadline(continuation: continuation, abort: abort)
            let operation = Task {
                do { try await write(); state.finish(.success(())) }
                catch { state.finish(.failure(error)) }
            }
            let timer = Task {
                do {
                    try await Task.sleep(nanoseconds: timeoutNanoseconds)
                    state.finish(.failure(WorkerStreamError.writeTimeout), timedOut: true)
                } catch {}
            }
            state.attach([operation, timer])
        }
    }

    private func attach(_ tasks: [Task<Void, Never>]) {
        lock.lock()
        let finished = completed
        if !finished { self.tasks = tasks }
        lock.unlock()
        if finished { for task in tasks { task.cancel() } }
    }

    private func finish(_ result: Result<Void, Error>, timedOut: Bool = false) {
        lock.lock()
        guard !completed else { lock.unlock(); return }
        completed = true
        let waiting = continuation
        let pending = tasks
        continuation = nil
        tasks = []
        lock.unlock()
        if timedOut, case .failure(let error) = result { abort(error) }
        for task in pending { task.cancel() }
        waiting?.resume(with: result)
    }
}

enum WorkerStreamFrame {
    static func encode(cluster: Data, previous: Data?) -> String {
        if previous == cluster { return ": heartbeat\n\n" }
        let event = previous == nil ? "snapshot" : "patch"
        return "event: \(event)\ndata: {\"cluster\":\(String(decoding: cluster, as: UTF8.self))}\n\n"
    }
}

actor WorkerStreamFeed {
    struct Subscription: Sendable {
        let id: UUID
        let stream: AsyncThrowingStream<Data, Error>
    }

    private let sample: @Sendable () async throws -> Data
    private let sleep: @Sendable () async throws -> Void
    private var clients: [UUID: AsyncThrowingStream<Data, Error>.Continuation] = [:]
    private var latest: Data?
    private var sampling: Task<Void, Never>?
    private var generation = 0
    private var stopped = false

    init(sample: @escaping @Sendable () async throws -> Data, sleep: @escaping @Sendable () async throws -> Void = { try await Task.sleep(nanoseconds: 5_000_000_000) }) {
        self.sample = sample
        self.sleep = sleep
    }

    func subscribe() -> Subscription {
        let id = UUID()
        let pair = AsyncThrowingStream<Data, Error>.makeStream(bufferingPolicy: .bufferingNewest(1))
        if stopped {
            pair.continuation.finish()
            return Subscription(id: id, stream: pair.stream)
        }
        clients[id] = pair.continuation
        pair.continuation.onTermination = { @Sendable [weak self] _ in
            Task { await self?.unsubscribe(id) }
        }
        if let latest { pair.continuation.yield(latest) }
        if sampling == nil {
            generation += 1
            let current = generation
            sampling = Task { await run(current) }
        }
        return Subscription(id: id, stream: pair.stream)
    }

    func unsubscribe(_ id: UUID) {
        clients.removeValue(forKey: id)?.finish()
        if clients.isEmpty {
            generation += 1
            sampling?.cancel()
            sampling = nil
            latest = nil
        }
    }

    func stop() {
        stopped = true
        generation += 1
        sampling?.cancel()
        sampling = nil
        latest = nil
        let continuations = clients.values
        clients.removeAll()
        for continuation in continuations { continuation.finish() }
    }

    private func run(_ current: Int) async {
        while !Task.isCancelled && current == generation && !clients.isEmpty {
            do {
                let value = try await sample()
                guard !Task.isCancelled && current == generation else { return }
                latest = value
                for continuation in clients.values { continuation.yield(value) }
                try await sleep()
            } catch {
                guard current == generation else { return }
                let continuations = clients.values
                clients.removeAll()
                sampling = nil
                latest = nil
                generation += 1
                for continuation in continuations { continuation.finish(throwing: error) }
                return
            }
        }
    }
}

