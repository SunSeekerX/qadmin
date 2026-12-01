import Foundation
import Vapor

struct WorkerStreamLifecycle: LifecycleHandler {
    let feed: WorkerStreamFeed

    func shutdown(_ application: Application) {
        let finished = DispatchSemaphore(value: 0)
        Task { await feed.stop(); finished.signal() }
        finished.wait()
    }
}
