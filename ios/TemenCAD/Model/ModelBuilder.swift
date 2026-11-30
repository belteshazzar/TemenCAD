import Foundation
import TemenCAD
#if canImport(os)
import os
#endif

/// Builds projects on the native TemenCAD core. A TemenCore is single-threaded, so it lives in an actor.
///
/// A build cannot take the app down: a script that never ends is stopped after `timeLimit` seconds (or by
/// `stop()`, from any thread), and one that wants more memory than the app can spare fails with an error,
/// where iOS would otherwise end the app.
actor ModelBuilder {
    private var core: TemenCore?
    /// The running core's stop, readable without waiting for the actor (which a running build holds).
    private nonisolated let stopper = StopBox()

    /// Seconds a build may run.
    static let timeLimit: TimeInterval = 120

    func build(_ project: Project) -> TemenBuildResult? {
        if core == nil, let c = try? TemenCore() { core = c; stopper.set(c.stopHandle) }
        guard let core else { return nil }
        core.memoryLimit = Self.memoryLimit()
        return core.build(files: project.files, timeLimit: Self.timeLimit)
    }

    /// Stops the build in progress, if any.
    nonisolated func stop() { stopper.get()?.stop() }

    /// Half of what the app may still allocate before iOS ends it: the build's own buffers, the meshes it hands
    /// back and what the geometry kernel allocates outside its meshes come on top of what the limit counts.
    /// Where the system does not say (the simulator, a Mac), 1.5 GB.
    static func memoryLimit() -> Int {
        var available = 0
        #if os(iOS) || os(visionOS)
        available = Int(os_proc_available_memory())
        #endif
        guard available > 0 else { return 1536 << 20 }
        return max(available / 2, 128 << 20)
    }

    /// The render sheet of built parts (the web app's, pixel for pixel).
    func render(parts: [TemenPart], views: [String], width: Int, height: Int, labels: Bool, section: (axis: String, value: Double)?, annotations: [String]) throws -> Data {
        if core == nil { core = try? TemenCore() }
        guard let core else { throw AppError( "The modelling core could not start.") }
        return try core.render(parts: parts, views: views, width: width, height: height, labels: labels, section: section, annotations: annotations)
    }
}

/// What the assistant reads after a build: the same shape as the web app's build report.
enum BuildReport {
    static func make(_ r: TemenBuildResult?) -> JSONValue {
        guard let r else { return ["ok": false, "error": ["message": "The modelling core could not start."]] }
        let warnings: [JSONValue] = r.messages.filter { $0.kind == .warning }.map { m in
            ["message": .string(m.text), "file": m.file.map(JSONValue.string) ?? .null, "line": m.line.map { .number(Double($0)) } ?? .null]
        }
        let logs: [JSONValue] = r.messages.filter { $0.kind == .log }.map { .string($0.text) }
        if let e = r.error {
            return ["ok": false, "error": ["message": .string(e.message), "file": .string(e.file ?? Project.entry),
                                           "line": e.line.map { .number(Double($0)) } ?? .null],
                    "warnings": .array(warnings), "log": .array(logs)]
        }
        let parts: [JSONValue] = r.parts.map { p in
            let (lo, hi) = bounds(p.positions)
            return ["name": .string(p.name), "volume": .number((p.volume * 100).rounded() / 100),
                    "size": .array(zip(lo, hi).map { .number((($1 - $0) * 100).rounded() / 100) }),
                    "min": .array(lo.map { .number(($0 * 100).rounded() / 100) }), "triangles": .number(Double(p.indices.count / 3)),
                    "ghost": .bool(p.ghost), "hidden": .bool(p.hidden)]
        }
        return ["ok": true, "parts": .array(parts), "warnings": .array(warnings), "log": .array(logs),
                "ms": .number((r.milliseconds * 10).rounded() / 10)]
    }

    /// A number as JS prints it for these captions: no trailing zeros ("5", "2.5").
    static func number(_ v: Double) -> String {
        v == v.rounded() && abs(v) < 1e15 ? String(Int(v)) : String(v)
    }

    static func bounds(_ p: [Float]) -> ([Double], [Double]) {
        var lo = [Double](repeating: .infinity, count: 3), hi = [Double](repeating: -.infinity, count: 3)
        var i = 0
        while i + 2 < p.count {
            for k in 0..<3 { let v = Double(p[i + k]); lo[k] = min(lo[k], v); hi[k] = max(hi[k], v) }
            i += 3
        }
        if lo[0] == .infinity { return ([0, 0, 0], [0, 0, 0]) }
        return (lo, hi)
    }

    /// One line for the chat: "Built 2 parts" or the error with its line.
    static func summary(_ r: TemenBuildResult?) -> String {
        guard let r else { return "The modelling core could not start." }
        if let e = r.error { return "\(e.file ?? Project.entry):\(e.line ?? 0) \(e.message)" }
        let n = r.parts.filter { !$0.hidden && !$0.ghost }.count
        return "Built \(n) part\(n == 1 ? "" : "s") in \(Int(r.milliseconds)) ms"
    }
}

/// Holds the core's stop handle for the actor's nonisolated stop().
private final class StopBox: @unchecked Sendable {
    private let lock = NSLock()
    private var handle: TemenStopHandle?
    func set(_ h: TemenStopHandle) { lock.lock(); handle = h; lock.unlock() }
    func get() -> TemenStopHandle? { lock.lock(); defer { lock.unlock() }; return handle }
}
