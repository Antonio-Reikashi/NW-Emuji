// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics
import CoreVideo
import Foundation
import QuartzCore
import Vision

final class ShellTextGuard: @unchecked Sendable {
    static let busyInterval = 1.0, calmInterval = 2.0, emptyInterval = 3.0
    static let captureWidth = 720, captureRate: Int32 = 8

    private let queue = DispatchQueue(label: "nw.textguard", qos: .background)
    private let lock = NSLock()
    private var busy = false
    private var stats = Stats()

    private var lastPass = 0.0
    private var interval = busyInterval
    private var calmPasses = 0
    private var confirm = false
    private var boxes: [Float] = []
    private var frameSignature: [UInt8] = []

    struct Stats: Sendable {
        var searches = 0, confirms = 0, reused = 0, dropped = 0
        var milliseconds: [Double] = []
        var lastRects = 0
    }

    func reset() {
        queue.async { [self] in
            lastPass = 0; interval = Self.busyInterval; calmPasses = 0; confirm = false; boxes = []; frameSignature = []
            lock.lock(); stats = Stats(); lock.unlock()
        }
    }

    func snapshot() -> Stats {
        lock.lock(); defer { lock.unlock() }
        return stats
    }

    func consume(_ buffer: CVPixelBuffer, time: Double) {
        lock.lock()
        if busy { stats.dropped += 1; lock.unlock(); return }
        busy = true
        lock.unlock()
        let box = PixelBox(buffer: buffer)
        queue.async { [self] in
            process(box.buffer, time: time)
            lock.lock(); busy = false; lock.unlock()
        }
    }

    private struct PixelBox: @unchecked Sendable { let buffer: CVPixelBuffer }

    private func process(_ buffer: CVPixelBuffer, time: Double) {
        if confirm {
            confirm = false
            count { $0.confirms += 1 }
            search(buffer, time: time)
            return
        }
        guard time - lastPass >= interval * 0.92 else { return }
        lastPass = time
        let whole = ShellLiveTextReader.signature(buffer, region: CGRect(x: 0, y: 0, width: 1, height: 1))
        if !boxes.isEmpty, ShellLiveTextReader.same(whole, frameSignature) {
            count { $0.reused += 1 }
            boxes.withUnsafeBufferPointer { _ = NWFrameProtection.trackRects($0.baseAddress, count: boxes.count / 4, time: time, interval: interval) }
            return
        }
        frameSignature = whole
        if search(buffer, time: time) {
            confirm = true
            calmPasses = 0
            interval = Self.busyInterval
        } else {
            calmPasses += 1
            if calmPasses >= 4 { interval = boxes.isEmpty ? Self.emptyInterval : Self.calmInterval }
        }
    }

    private func count(_ change: (inout Stats) -> Void) {
        lock.lock(); change(&stats); lock.unlock()
    }

    @discardableResult
    private func search(_ buffer: CVPixelBuffer, time: Double) -> Bool {
        let started = CACurrentMediaTime()
        let request = VNRecognizeTextRequest()
        request.recognitionLevel = .accurate
        request.recognitionLanguages = ["ja-JP"]
        request.usesLanguageCorrection = false
        request.preferBackgroundProcessing = true
        var found: [Float] = []
        if (try? VNImageRequestHandler(cvPixelBuffer: buffer, options: [:]).perform([request])) != nil {
            for observation in request.results ?? [] {
                let b = observation.boundingBox
                found += [Float(b.minX), Float(1 - b.maxY), Float(b.width), Float(b.height)]
            }
        }
        let elapsed = (CACurrentMediaTime() - started) * 1000
        count {
            $0.searches += 1
            $0.milliseconds.append(elapsed)
            if $0.milliseconds.count > 240 { $0.milliseconds.removeFirst($0.milliseconds.count - 240) }
            $0.lastRects = found.count / 4
        }
        boxes = found
        return found.withUnsafeBufferPointer { NWFrameProtection.trackRects($0.baseAddress, count: found.count / 4, time: time, interval: interval) }
    }
}
