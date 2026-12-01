import XCTest
import Vapor
import NIOCore
import NIOPosix
import AsyncHTTPClient
@testable import App

private actor WorkerHTTPFixture {
    var value = 1
    var samples = 0
    var permission = true
    var validSession = true
    var validTenant = true
    let large: Bool

    init(large: Bool = false) { self.large = large }
    func sample() throws -> Data {
        samples += 1
        let metrics: [String: Any] = ["worker": ["cpu": value, "padding": large ? String(repeating: "x", count: 16 * 1024 * 1024) : ""]]
        return try JSONSerialization.data(withJSONObject: ["workers": [["id": "worker", "lang": "go"]], "metrics": metrics, "slots": [:]], options: .sortedKeys)
    }
    func authorize(_ token: String?) throws {
        guard token == "Bearer fixture", validSession else { throw Abort(.unauthorized) }
        guard permission, validTenant else { throw Abort(.forbidden) }
    }
    func setValue(_ value: Int) { self.value = value }
    func revokePermission() { permission = false }
    func restorePermission() { permission = true }
    func expireSession() { validSession = false }
    func expireTenant() { validTenant = false }
    func restoreTenant() { validTenant = true }
    func count() -> Int { samples }
}

private final class IgnoreWorkerBytes: ChannelInboundHandler {
    typealias InboundIn = ByteBuffer
    private var firstRead: EventLoopPromise<Void>?
    private var prefix = ""
    init(firstRead: EventLoopPromise<Void>) { self.firstRead = firstRead }
    func channelRead(context: ChannelHandlerContext, data: NIOAny) {
        guard firstRead != nil else { return }
        prefix += String(buffer: unwrapInboundIn(data))
        if prefix.contains("event: snapshot\n") {
            firstRead?.succeed(())
            firstRead = nil
            prefix = ""
        } else {
            context.read()
        }
    }
    func channelInactive(context: ChannelHandlerContext) {
        firstRead?.fail(ChannelError.eof)
        firstRead = nil
        context.fireChannelInactive()
    }
    func errorCaught(context: ChannelHandlerContext, error: Error) { context.close(promise: nil) }
}

private struct WorkerFrameReader {
    private var iterator: HTTPClientResponse.Body.AsyncIterator
    private var pending = ""

    init(_ body: HTTPClientResponse.Body) { iterator = body.makeAsyncIterator() }

    mutating func nextFrame() async throws -> String? {
        while true {
            if let boundary = pending.range(of: "\n\n") {
                let frame = String(pending[..<boundary.lowerBound])
                pending.removeSubrange(..<boundary.upperBound)
                return frame
            }
            guard let chunk = try await iterator.next() else { return nil }
            pending += String(buffer: chunk)
        }
    }

    mutating func nextData() async throws -> String {
        for _ in 0..<30 {
            guard let frame = try await nextFrame() else { return "" }
            if frame.hasPrefix("event:") { return frame }
        }
        XCTFail("No SSE data frame")
        return ""
    }
}

final class WorkerStreamHTTPTests: XCTestCase {
    private func server(large: Bool = false) async throws -> (Application, WorkerHTTPFixture, WorkerStreamFeed, Int) {
        let app = try await Application.make(.testing)
        app.logger.logLevel = .critical
        let fixture = WorkerHTTPFixture(large: large)
        let feed = WorkerStreamFeed(sample: { try await fixture.sample() }, sleep: { try await Task.sleep(nanoseconds: 20_000_000) })
        app.get("api-swift", "monitor", "dashboard", "worker-stream") { req async throws -> Response in
            let token = req.headers.first(name: .authorization)
            return try await WorkerController.response(feed: feed, logger: req.logger, writeTimeoutNanoseconds: large ? 50_000_000 : 2_000_000_000, authorize: { try await fixture.authorize(token) })
        }
        try await app.server.start(address: .hostname("127.0.0.1", port: 0))
        let port = try XCTUnwrap(app.http.server.shared.localAddress?.port)
        return (app, fixture, feed, port)
    }

    private func request(_ port: Int, authorized: Bool = true) -> HTTPClientRequest {
        var request = HTTPClientRequest(url: "http://127.0.0.1:\(port)/api-swift/monitor/dashboard/worker-stream")
        if authorized { request.headers.add(name: "Authorization", value: "Bearer fixture") }
        return request
    }

    func testRealHTTPFramesPermissionsRevocationAndReconnect() async throws {
        let (app, fixture, feed, port) = try await server()
        let client = HTTPClient(eventLoopGroupProvider: .shared(app.eventLoopGroup))
        do {
            let denied = try await client.execute(request(port, authorized: false), timeout: .seconds(3))
            XCTAssertEqual(denied.status, .unauthorized)
            let deniedSamples = await fixture.count()
            XCTAssertEqual(deniedSamples, 0)
            let response = try await client.execute(request(port), timeout: .seconds(3))
            XCTAssertEqual(response.status, .ok)
            XCTAssertEqual(response.headers.first(name: "content-type"), "text/event-stream")
            var reader = WorkerFrameReader(response.body)
            let first = try await reader.nextData()
            XCTAssertTrue(first.hasPrefix("event: snapshot\n"))
            XCTAssertTrue(first.contains("\"cluster\":"))
            XCTAssertFalse(first.contains("\"server\":"))
            XCTAssertFalse(first.contains("\"mysql\":"))
            XCTAssertTrue(first.contains("\"cpu\":1"))

            await fixture.setValue(2)
            let patch = try await reader.nextData()
            XCTAssertTrue(patch.hasPrefix("event: patch\n"))
            XCTAssertTrue(patch.contains("\"cpu\":2"))
            let revokedAt = Date()
            await fixture.revokePermission()
            do {
                while let frame = try await reader.nextFrame() { XCTAssertFalse(frame.hasPrefix("event:"), "revoked stream emitted metrics") }
            } catch {}
            XCTAssertLessThan(Date().timeIntervalSince(revokedAt), 1, "permission revocation waited for the client timeout")
            try await Task.sleep(nanoseconds: 100_000_000)
            let stopped = await fixture.count()
            try await Task.sleep(nanoseconds: 80_000_000)
            let after = await fixture.count()
            XCTAssertEqual(stopped, after)

            let noPermission = try await client.execute(request(port), timeout: .seconds(3))
            XCTAssertEqual(noPermission.status, .forbidden)
            await fixture.restorePermission()
            let reconnected = try await client.execute(request(port), timeout: .seconds(3))
            var reconnectedReader = WorkerFrameReader(reconnected.body)
            let resync = try await reconnectedReader.nextData()
            XCTAssertTrue(resync.hasPrefix("event: snapshot\n"))
            XCTAssertTrue(resync.contains("\"cpu\":2"))
            let tenantExpiredAt = Date()
            await fixture.expireTenant()
            do { while try await reconnectedReader.nextFrame() != nil {} } catch {}
            XCTAssertLessThan(Date().timeIntervalSince(tenantExpiredAt), 1, "tenant expiry waited for the client timeout")
            let invalidTenant = try await client.execute(request(port), timeout: .seconds(3))
            XCTAssertEqual(invalidTenant.status, .forbidden)
            await fixture.restoreTenant()
            let sessionStream = try await client.execute(request(port), timeout: .seconds(3))
            var sessionReader = WorkerFrameReader(sessionStream.body)
            let sessionSnapshot = try await sessionReader.nextData()
            XCTAssertTrue(sessionSnapshot.hasPrefix("event: snapshot\n"))
            let sessionExpiredAt = Date()
            await fixture.expireSession()
            do { while try await sessionReader.nextFrame() != nil {} } catch {}
            XCTAssertLessThan(Date().timeIntervalSince(sessionExpiredAt), 1, "session expiry waited for the client timeout")
            let invalidSession = try await client.execute(request(port), timeout: .seconds(3))
            XCTAssertEqual(invalidSession.status, .unauthorized)
        } catch {
            await feed.stop()
            try? await client.shutdown()
            await app.server.shutdown()
            try? await app.asyncShutdown()
            throw error
        }
        await feed.stop()
        try await client.shutdown()
        await app.server.shutdown()
        try await app.asyncShutdown()
    }

    func testRealClientDisconnectReleasesSampler() async throws {
        let (app, fixture, feed, port) = try await server()
        let client = HTTPClient(eventLoopGroupProvider: .shared(app.eventLoopGroup))
        do {
            let response = try await client.execute(request(port), timeout: .seconds(3))
            var reader = WorkerFrameReader(response.body)
            let snapshot = try await reader.nextData()
            XCTAssertTrue(snapshot.contains("event: snapshot"))
            try await client.shutdown()
            try await Task.sleep(nanoseconds: 150_000_000)
            let before = await fixture.count()
            try await Task.sleep(nanoseconds: 80_000_000)
            let after = await fixture.count()
            XCTAssertEqual(before, after)
        } catch {
            await feed.stop()
            try? await client.shutdown()
            await app.server.shutdown()
            try? await app.asyncShutdown()
            throw error
        }
        await feed.stop()
        await app.server.shutdown()
        try await app.asyncShutdown()
    }

    func testSlowRealSocketIsClosedByWriteDeadline() async throws {
        let (app, fixture, feed, port) = try await server(large: true)
        let firstRead = app.eventLoopGroup.next().makePromise(of: Void.self)
        let channel = try await ClientBootstrap(group: app.eventLoopGroup)
            .channelOption(ChannelOptions.autoRead, value: false)
            .channelOption(ChannelOptions.socketOption(.so_rcvbuf), value: 1024)
            .channelInitializer { channel in channel.pipeline.addHandler(IgnoreWorkerBytes(firstRead: firstRead)) }
            .connect(host: "127.0.0.1", port: port).get()
        do {
            let raw = "GET /api-swift/monitor/dashboard/worker-stream HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer fixture\r\n\r\n"
            try await channel.writeAndFlush(ByteBuffer(string: raw)).get()
            let firstReadDeadline = channel.eventLoop.scheduleTask(in: .seconds(3)) { channel.close(promise: nil) }
            channel.read()
            try await firstRead.futureResult.get()
            firstReadDeadline.cancel()
            try await Task.sleep(nanoseconds: 200_000_000)
            let stopped = await fixture.count()
            XCTAssertGreaterThan(stopped, 0)
            try await Task.sleep(nanoseconds: 200_000_000)
            let after = await fixture.count()
            XCTAssertEqual(stopped, after, "blocked socket retained a live sampling subscriber")
            try await channel.setOption(ChannelOptions.autoRead, value: true).get()
            let closeStarted = Date()
            let closeDeadline = channel.eventLoop.scheduleTask(in: .seconds(3)) { channel.close(promise: nil) }
            try await channel.closeFuture.get()
            closeDeadline.cancel()
            XCTAssertLessThan(Date().timeIntervalSince(closeStarted), 2, "server did not close the timed out writer connection")
        } catch {
            try? await channel.close().get()
            await feed.stop()
            await app.server.shutdown()
            try? await app.asyncShutdown()
            throw error
        }
        await feed.stop()
        await app.server.shutdown()
        try await app.asyncShutdown()
    }
}

