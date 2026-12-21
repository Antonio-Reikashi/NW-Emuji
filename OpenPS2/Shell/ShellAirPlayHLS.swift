// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import CoreMedia
import Network
import UniformTypeIdentifiers
import VideoToolbox

final class ShellHLSStore: @unchecked Sendable {
    struct Segment {
        let sequence: Int
        let epoch: Int
        let duration: Double
        let data: Data
        let discontinuity: Bool
        let start: Double
        let published: Double
    }
    struct Part { let index: Int; let duration: Double; let independent: Bool; let data: Data; let published: Double }
    struct Variant { var codecs: String; var width: Int; var height: Int; var bandwidth: Int; var fps: Int }

    let token: String
    let window: Int
    let partTarget: Double?
    var onChange: (@Sendable () -> Void)?
    private let lock = NSLock()
    private var inits: [Int: Data] = [:]
    private var segments: [Segment] = []
    private var parts: [Int: [Part]] = [:]
    private var nextSequence = 0
    private var discontinuitySequence = 0
    private var targetDuration: Int
    private let startOffset: Double?
    private let peakFactor: Int
    private let wallOffset = Date().timeIntervalSince1970 - CACurrentMediaTime()
    private var variant = Variant(codecs: "avc1.640028,mp4a.40.2", width: 1280, height: 720, bandwidth: 6_000_000, fps: 60)

    init(segmentDuration: Double, window: Int, startOffset: Double?, partTarget: Double? = nil) {
        token = UUID().uuidString.replacingOccurrences(of: "-", with: "").prefix(16).lowercased()
        targetDuration = max(1, Int(segmentDuration.rounded(.up)))
        self.window = max(window, Int((3 * Double(targetDuration) / segmentDuration).rounded(.up)))
        peakFactor = segmentDuration < 1 || partTarget != nil ? 4 : 3
        self.startOffset = startOffset
        self.partTarget = partTarget
    }

    func setInit(_ data: Data, epoch: Int, variant: Variant) {
        lock.lock()
        inits[epoch] = data
        self.variant = variant
        inits = inits.filter { $0.key >= epoch - 2 }
        lock.unlock()
        onChange?()
    }

    func discardUnfinished() {
        lock.lock(); parts[nextSequence] = nil; lock.unlock()
        onChange?()
    }

    func addPart(duration: Double, independent: Bool, data: Data) {
        lock.lock()
        var list = parts[nextSequence] ?? []
        list.append(Part(index: list.count, duration: duration, independent: independent, data: data, published: CACurrentMediaTime()))
        parts[nextSequence] = list
        lock.unlock()
        onChange?()
    }

    func add(epoch: Int, duration: Double, data: Data, start: Double, finalPart: (duration: Double, independent: Bool, data: Data)? = nil) {
        lock.lock()
        if let finalPart {
            var list = parts[nextSequence] ?? []
            list.append(Part(index: list.count, duration: finalPart.duration, independent: finalPart.independent, data: finalPart.data,
                             published: CACurrentMediaTime()))
            parts[nextSequence] = list
        }
        let discontinuity = segments.last.map { $0.epoch != epoch } ?? false
        segments.append(Segment(sequence: nextSequence, epoch: epoch, duration: duration, data: data,
                                discontinuity: discontinuity, start: start, published: CACurrentMediaTime()))
        nextSequence += 1
        targetDuration = max(targetDuration, Int(duration.rounded()))
        while segments.count > window + 4 {
            if segments.removeFirst().discontinuity { discontinuitySequence += 1 }
        }
        parts = parts.filter { $0.key >= nextSequence - 4 }
        lock.unlock()
        onChange?()
    }

    var segmentCount: Int { lock.lock(); defer { lock.unlock() }; return segments.count }
    var partCount: Int { lock.lock(); defer { lock.unlock() }; return parts.values.reduce(0) { $0 + $1.count } }
    var lastSegment: Segment? { lock.lock(); defer { lock.unlock() }; return segments.last }

    private func dateTime(_ host: Double) -> String {
        let formatter = ISO8601DateFormatter()
        formatter.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        return formatter.string(from: Date(timeIntervalSince1970: wallOffset + host))
    }

    func playlist() -> String {
        lock.lock(); defer { lock.unlock() }
        let listed = Array(segments.suffix(window))
        let removed = segments.prefix(segments.count - listed.count)
        let discontinuities = discontinuitySequence + removed.filter(\.discontinuity).count
        var lines = ["#EXTM3U", "#EXT-X-VERSION:\(partTarget == nil ? 7 : 9)", "#EXT-X-TARGETDURATION:\(targetDuration)"]
        if let partTarget {
            lines.append(String(format: "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,PART-HOLD-BACK=%.3f", 3 * partTarget))
            lines.append(String(format: "#EXT-X-PART-INF:PART-TARGET=%.5f", partTarget))
        }
        lines += ["#EXT-X-MEDIA-SEQUENCE:\(listed.first?.sequence ?? 0)", "#EXT-X-DISCONTINUITY-SEQUENCE:\(discontinuities)",
                  "#EXT-X-INDEPENDENT-SEGMENTS"]
        if let startOffset { lines.append(String(format: "#EXT-X-START:TIME-OFFSET=-%.3f,PRECISE=YES", startOffset)) }
        func partLines(_ sequence: Int) {
            for part in parts[sequence] ?? [] {
                lines.append(String(format: "#EXT-X-PART:DURATION=%.5f,URI=\"part-%d.%d.m4s\"%@", part.duration, sequence, part.index,
                                    part.independent ? ",INDEPENDENT=YES" : ""))
            }
        }
        for (index, segment) in listed.enumerated() {
            if index > 0, segment.discontinuity { lines.append("#EXT-X-DISCONTINUITY") }
            if index == 0 || segment.discontinuity { lines.append("#EXT-X-MAP:URI=\"init-\(segment.epoch).mp4\"") }
            lines.append("#EXT-X-PROGRAM-DATE-TIME:" + dateTime(segment.start))
            if partTarget != nil, segment.sequence >= nextSequence - 3 { partLines(segment.sequence) }
            lines.append(String(format: "#EXTINF:%.5f,", segment.duration))
            lines.append("seg-\(segment.sequence).m4s")
        }
        if partTarget != nil {
            partLines(nextSequence)
            lines.append("#EXT-X-PRELOAD-HINT:TYPE=PART,URI=\"part-\(nextSequence).\(parts[nextSequence]?.count ?? 0).m4s\"")
        }
        return lines.joined(separator: "\n") + "\n"
    }

    func master() -> String {
        lock.lock(); defer { lock.unlock() }
        let v = variant
        return """
        #EXTM3U
        #EXT-X-VERSION:7
        #EXT-X-INDEPENDENT-SEGMENTS
        #EXT-X-STREAM-INF:BANDWIDTH=\(v.bandwidth * peakFactor),AVERAGE-BANDWIDTH=\(v.bandwidth * 5 / 4),CODECS="\(v.codecs)",RESOLUTION=\(v.width)x\(v.height),FRAME-RATE=\(String(format: "%.3f", Double(v.fps)))
        live.m3u8

        """
    }

    func has(msn: Int, part: Int?) -> Bool {
        lock.lock(); defer { lock.unlock() }
        if msn < nextSequence { return true }
        guard msn == nextSequence, let part else { return false }
        return (parts[msn]?.count ?? 0) > part
    }
    var buildingSequence: Int { lock.lock(); defer { lock.unlock() }; return nextSequence }

    func resource(_ name: String) -> (Data, String)? {
        switch name {
        case "live.m3u8": return (Data(playlist().utf8), "application/vnd.apple.mpegurl")
        case "master.m3u8": return (Data(master().utf8), "application/vnd.apple.mpegurl")
        default: break
        }
        lock.lock(); defer { lock.unlock() }
        if name.hasPrefix("init-"), name.hasSuffix(".mp4"), let epoch = Int(name.dropFirst(5).dropLast(4)), let data = inits[epoch] {
            return (data, "video/mp4")
        }
        if name.hasPrefix("seg-"), name.hasSuffix(".m4s"), let sequence = Int(name.dropFirst(4).dropLast(4)),
           let segment = segments.first(where: { $0.sequence == sequence }) {
            return (segment.data, "video/iso.segment")
        }
        if let (sequence, index) = Self.partName(name), let part = parts[sequence]?.first(where: { $0.index == index }) {
            return (part.data, "video/iso.segment")
        }
        return nil
    }

    static func partName(_ name: String) -> (Int, Int)? {
        guard name.hasPrefix("part-"), name.hasSuffix(".m4s") else { return nil }
        let numbers = name.dropFirst(5).dropLast(4).split(separator: ".")
        guard numbers.count == 2, let sequence = Int(numbers[0]), let index = Int(numbers[1]) else { return nil }
        return (sequence, index)
    }

    func statistics() -> (count: Int, readyDelay: Double, bytes: Double, duration: Double) {
        lock.lock(); defer { lock.unlock() }
        guard !segments.isEmpty else { return (0, 0, 0, 0) }
        let n = Double(segments.count)
        return (nextSequence, segments.map { $0.published - $0.start }.reduce(0, +) / n,
                Double(segments.map(\.data.count).reduce(0, +)) / n, segments.map(\.duration).reduce(0, +) / n)
    }
}

struct ShellHLSConfiguration: Sendable {
    var width: Int
    var height: Int
    var fps: Int
    var bitrate: Int
    var segment: Double
    var epoch: Int
}

private struct ShellPixelBox: @unchecked Sendable { let buffer: CVPixelBuffer }

final class ShellHLSPackager: @unchecked Sendable {
    let configuration: ShellHLSConfiguration
    private let store: ShellHLSStore
    private let queue = DispatchQueue(label: "nw.airplay.packager", qos: .userInitiated)
    private var writer: AVAssetWriter?
    private var videoInput: AVAssetWriterInput?
    private var adaptor: AVAssetWriterInputPixelBufferAdaptor?
    private var audioInput: AVAssetWriterInput?
    private var audioFormat: CMAudioFormatDescription?
    private var audioNext: Int64?
    private var audioTimer: DispatchSourceTimer?
    private var audioScratch = [Float](repeating: 0, count: 9600 * 2)
    private let stateLock = NSLock()
    private var lastVideoTime = -Double.infinity
    private var stopped = false
    private lazy var writerDelegate = ShellHLSWriterDelegate(packager: self)
    private(set) var encodedFrames = 0
    private(set) var droppedFrames = 0
    private(set) var encodeMilliseconds = 0.0
    private(set) var audioSilenceFrames: Int64 = 0
    private(set) var audioGameFrames: Int64 = 0
    private(set) var audioAppendFailures = 0
    private(set) var audioTimelineLag = 0.0, readLag = 0.0, lagSamples = 0, readSamples = 0
    private(set) var failure: String?
    var writerState: String {
        guard let writer else { return "none" }
        return "\(writer.status.rawValue) \(writer.error.map { "\($0 as NSError)" } ?? "")"
    }

    init(configuration: ShellHLSConfiguration, store: ShellHLSStore) {
        self.configuration = configuration
        self.store = store
    }

    func start() -> Bool {
        let timer = DispatchSource.makeTimerSource(queue: queue)
        timer.schedule(deadline: .now() + 0.02, repeating: 0.02, leeway: .milliseconds(4))
        timer.setEventHandler { [weak self] in self?.pumpAudio(); self?.repeatIfIdle() }
        timer.resume()
        audioTimer = timer
        return true
    }

    func stop() {
        stateLock.lock(); stopped = true; stateLock.unlock()
        audioTimer?.cancel(); audioTimer = nil
        queue.async { [self] in
            if let writer, writer.status == .writing { writer.cancelWriting() }
            writer = nil; videoInput = nil; audioInput = nil; adaptor = nil
        }
    }

    func encode(_ buffer: CVPixelBuffer, time: Double) {
        stateLock.lock()
        guard !stopped, time > lastVideoTime else { stateLock.unlock(); return }
        lastVideoTime = time
        stateLock.unlock()
        let box = ShellPixelBox(buffer: buffer)
        queue.async { [self] in self.lastBuffer = box.buffer; self.writeVideo(box.buffer, time: time) }
    }

    private var lastBuffer: CVPixelBuffer?
    private var lastAppended = -Double.infinity
    private func repeatIfIdle() {
        guard let lastBuffer else { return }
        let now = CACurrentMediaTime()
        stateLock.lock()
        let idle = !stopped && now - lastVideoTime > 0.1
        if idle { lastVideoTime = now }
        stateLock.unlock()
        if idle { writeVideo(lastBuffer, time: now) }
    }

    private func writeVideo(_ buffer: CVPixelBuffer, time: Double) {
        stateLock.lock(); let ended = stopped; stateLock.unlock()
        if ended { return }
        guard time > lastAppended else { return }
        lastAppended = time
        let pts = CMTime(seconds: time, preferredTimescale: 90_000)
        if writer == nil { createWriter(start: pts) }
        guard let writer, writer.status == .writing, let videoInput, let adaptor else { return }
        let begin = CACurrentMediaTime()
        if videoInput.isReadyForMoreMediaData, adaptor.append(buffer, withPresentationTime: pts) {
            encodedFrames += 1
            encodeMilliseconds += (CACurrentMediaTime() - begin) * 1000
        } else {
            droppedFrames += 1
        }
    }

    private func createWriter(start: CMTime) {
        let c = configuration
        let writer = AVAssetWriter(contentType: UTType(AVFileType.mp4.rawValue)!)
        writer.outputFileTypeProfile = .mpeg4AppleHLS
        writer.preferredOutputSegmentInterval = CMTime(seconds: c.segment, preferredTimescale: 1000)
        writer.initialSegmentStartTime = start
        writer.delegate = writerDelegate
        var compression: [String: Any] = [
            AVVideoAverageBitRateKey: c.bitrate,
            AVVideoMaxKeyFrameIntervalDurationKey: c.segment,
            AVVideoMaxKeyFrameIntervalKey: max(1, Int(Double(c.fps) * c.segment)),
            AVVideoAllowFrameReorderingKey: false,
            AVVideoExpectedSourceFrameRateKey: c.fps,
            AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
            AVVideoH264EntropyModeKey: AVVideoH264EntropyModeCABAC,
        ]
        func settings(_ compression: [String: Any]) -> [String: Any] {
            [AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: c.width, AVVideoHeightKey: c.height, AVVideoCompressionPropertiesKey: compression]
        }
        var tuned = compression
        tuned[kVTCompressionPropertyKey_RealTime as String] = true
        tuned[kVTCompressionPropertyKey_DataRateLimits as String] = [c.bitrate * 3 / 2 / 8, 1]
        if writer.canApply(outputSettings: settings(tuned), forMediaType: .video) { compression = tuned }
        let video = AVAssetWriterInput(mediaType: .video, outputSettings: settings(compression))
        video.expectsMediaDataInRealTime = true
        let adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: video, sourcePixelBufferAttributes: nil)
        var description = AudioStreamBasicDescription(mSampleRate: 48_000, mFormatID: kAudioFormatLinearPCM,
                                                      mFormatFlags: kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
                                                      mBytesPerPacket: 8, mFramesPerPacket: 1, mBytesPerFrame: 8,
                                                      mChannelsPerFrame: 2, mBitsPerChannel: 32, mReserved: 0)
        var audioFormat: CMAudioFormatDescription?
        CMAudioFormatDescriptionCreate(allocator: nil, asbd: &description, layoutSize: 0, layout: nil, magicCookieSize: 0,
                                       magicCookie: nil, extensions: nil, formatDescriptionOut: &audioFormat)
        let audio = AVAssetWriterInput(mediaType: .audio, outputSettings: [AVFormatIDKey: kAudioFormatMPEG4AAC, AVSampleRateKey: 48_000,
                                                                          AVNumberOfChannelsKey: 2, AVEncoderBitRateKey: 128_000],
                                       sourceFormatHint: audioFormat)
        audio.expectsMediaDataInRealTime = true
        guard writer.canAdd(video), writer.canAdd(audio) else { failure = "AVAssetWriter inputs"; return }
        writer.add(video); writer.add(audio)
        guard writer.startWriting() else { failure = "startWriting: \(writer.error.map { "\($0 as NSError)" } ?? "?")"; return }
        writer.startSession(atSourceTime: start)
        self.writer = writer; videoInput = video; audioInput = audio; self.audioFormat = audioFormat; self.adaptor = adaptor
        audioNext = Int64((start.seconds * 48_000).rounded())
        pendingVariant = ShellHLSStore.Variant(codecs: "avc1.640028,mp4a.40.2", width: c.width, height: c.height,
                                               bandwidth: c.bitrate + 160_000, fps: c.fps)
    }
    private var pendingVariant: ShellHLSStore.Variant?

    private func pumpAudio() {
        var end = 0.0
        let frames = audioScratch.withUnsafeMutableBufferPointer { NWStreamAudioRead($0.baseAddress!, 9600, &end) }
        guard writer?.status == .writing, var next = audioNext else { return }
        if frames > 0 {
            let first = Int64(((end * 48_000) - Double(frames)).rounded())
            var skip = 0
            if first > next + 1920 {
                appendSilence(from: next, to: first); next = first
            } else if first < next - 1920 {
                skip = Int(next - first)
            }
            if skip < Int(frames) {
                appendAudio(Array(audioScratch[(skip * 2)..<(Int(frames) * 2)]), at: next)
                next += Int64(Int(frames) - skip)
                audioGameFrames += Int64(Int(frames) - skip)
            }
        }
        let floor = Int64(((CACurrentMediaTime() - 0.2) * 48_000).rounded())
        if next < floor { appendSilence(from: next, to: floor); next = floor }
        audioNext = next
        let now = CACurrentMediaTime()
        lagSamples += 1; audioTimelineLag += now - Double(next) / 48_000
        if frames > 0 { readLag += now - end; readSamples += 1 }
    }

    private func appendSilence(from start: Int64, to end: Int64) {
        var position = start
        while position < end {
            let count = Int(min(end - position, 4800))
            appendAudio([Float](repeating: 0, count: count * 2), at: position)
            audioSilenceFrames += Int64(count)
            position += Int64(count)
        }
    }

    private func appendAudio(_ samples: [Float], at frame: Int64) {
        guard let audioInput, let audioFormat, audioInput.isReadyForMoreMediaData, !samples.isEmpty else { return }
        let frames = samples.count / 2
        var block: CMBlockBuffer?
        let bytes = samples.count * MemoryLayout<Float>.size
        guard CMBlockBufferCreateWithMemoryBlock(allocator: nil, memoryBlock: nil, blockLength: bytes, blockAllocator: nil,
                                                 customBlockSource: nil, offsetToData: 0, dataLength: bytes, flags: 0,
                                                 blockBufferOut: &block) == noErr, let block else { return }
        _ = samples.withUnsafeBytes { CMBlockBufferReplaceDataBytes(with: $0.baseAddress!, blockBuffer: block, offsetIntoDestination: 0, dataLength: bytes) }
        var sample: CMSampleBuffer?
        guard CMAudioSampleBufferCreateReadyWithPacketDescriptions(allocator: nil, dataBuffer: block, formatDescription: audioFormat,
                                                                   sampleCount: frames, presentationTimeStamp: CMTime(value: frame, timescale: 48_000),
                                                                   packetDescriptions: nil, sampleBufferOut: &sample) == noErr, let sample else { return }
        if !audioInput.append(sample) { audioAppendFailures += 1 }
    }

    fileprivate func segment(_ segmentData: Data, segmentType: AVAssetSegmentType, segmentReport: AVAssetSegmentReport?) {
        switch segmentType {
        case .initialization:
            var variant = pendingVariant ?? ShellHLSStore.Variant(codecs: "", width: configuration.width, height: configuration.height,
                                                                  bandwidth: configuration.bitrate + 160_000, fps: configuration.fps)
            variant.codecs = (Self.avcCodec(in: segmentData) ?? "avc1.640028") + ",mp4a.40.2"
            store.setInit(segmentData, epoch: configuration.epoch, variant: variant)
        case .separable:
            let video = segmentReport?.trackReports.first { $0.mediaType == .video } ?? segmentReport?.trackReports.first
            let duration = video.map { $0.duration.seconds } ?? configuration.segment
            let start = video.map { $0.earliestPresentationTimeStamp.seconds } ?? CACurrentMediaTime()
            store.add(epoch: configuration.epoch, duration: duration.isFinite && duration > 0 ? duration : configuration.segment,
                      data: segmentData, start: start)
        @unknown default: break
        }
    }

    private static func avcCodec(in initSegment: Data) -> String? {
        guard let range = initSegment.range(of: Data("avcC".utf8)) else { return nil }
        let i = range.upperBound
        guard initSegment.count > i + 3 else { return nil }
        return String(format: "avc1.%02X%02X%02X", initSegment[i + 1], initSegment[i + 2], initSegment[i + 3])
    }
}

private final class ShellHLSWriterDelegate: NSObject, AVAssetWriterDelegate {
    unowned let packager: ShellHLSPackager
    init(packager: ShellHLSPackager) { self.packager = packager }
    func assetWriter(_ writer: AVAssetWriter, didOutputSegmentData segmentData: Data, segmentType: AVAssetSegmentType,
                     segmentReport: AVAssetSegmentReport?) {
        packager.segment(segmentData, segmentType: segmentType, segmentReport: segmentReport)
    }
}

final class ShellHLSServer: @unchecked Sendable {
    let store: ShellHLSStore
    private let queue = DispatchQueue(label: "nw.airplay.http", qos: .userInitiated)
    private var listener: NWListener?
    private let lock = NSLock()
    private var connections: [ObjectIdentifier: NWConnection] = [:]
    private(set) var requests = 0
    private(set) var bytesSent = 0
    static let preferredPort: UInt16 = 8642

    init(store: ShellHLSStore) {
        self.store = store
        store.onChange = { [weak self] in self?.queue.async { self?.serviceWaiters() } }
    }

    func start(ready: @escaping @Sendable (UInt16?) -> Void) {
        start(port: Self.preferredPort, ready: ready)
    }

    private func start(port: UInt16, ready: @escaping @Sendable (UInt16?) -> Void) {
        let parameters = NWParameters.tcp
        parameters.allowLocalEndpointReuse = true
        guard let listener = try? NWListener(using: parameters, on: port == 0 ? .any : NWEndpoint.Port(rawValue: port)!) else {
            if port != 0 { start(port: 0, ready: ready) } else { DispatchQueue.main.async { ready(nil) } }
            return
        }
        self.listener = listener
        listener.stateUpdateHandler = { [weak self, weak listener] state in
            switch state {
            case .ready:
                let bound = listener?.port?.rawValue
                DispatchQueue.main.async { ready(bound) }
            case .failed:
                listener?.cancel()
                if port != 0 { self?.start(port: 0, ready: ready) } else { DispatchQueue.main.async { ready(nil) } }
            default: break
            }
        }
        listener.newConnectionHandler = { [weak self] connection in self?.accept(connection) }
        listener.start(queue: queue)
    }

    func stop() {
        listener?.cancel(); listener = nil
        lock.lock(); let all = Array(connections.values); connections.removeAll(); lock.unlock()
        all.forEach { $0.cancel() }
    }

    static func isLocalPeer(_ endpoint: NWEndpoint) -> Bool {
        guard case .hostPort(let host, _) = endpoint else { return false }
        switch host {
        case .ipv4(let address):
            let b = [UInt8](address.rawValue)
            guard b.count == 4 else { return false }
            return b[0] == 10 || b[0] == 127 || (b[0] == 172 && (16...31).contains(b[1])) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254)
        case .ipv6(let address):
            if address.isLoopback || address.isLinkLocal { return true }
            if let v4 = address.asIPv4 { return isLocalPeer(.hostPort(host: .ipv4(v4), port: 0)) }
            let b = [UInt8](address.rawValue)
            return b.first.map { $0 & 0xFE == 0xFC } ?? false
        default: return false
        }
    }

    private func accept(_ connection: NWConnection) {
        guard Self.isLocalPeer(connection.endpoint) else { connection.cancel(); return }
        lock.lock(); connections[ObjectIdentifier(connection)] = connection; lock.unlock()
        connection.stateUpdateHandler = { [weak self, weak connection] state in
            switch state {
            case .failed, .cancelled:
                guard let self, let connection else { return }
                self.lock.lock(); self.connections[ObjectIdentifier(connection)] = nil; self.lock.unlock()
            default: break
            }
        }
        connection.start(queue: queue)
        receive(connection, buffer: Data())
    }

    private func receive(_ connection: NWConnection, buffer: Data) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 64 * 1024) { [weak self] data, _, complete, error in
            guard let self else { return }
            var pending = buffer
            if let data { pending.append(data) }
            if pending.count > 64 * 1024 { connection.cancel(); return }
            if let range = pending.range(of: Data("\r\n\r\n".utf8)) {
                let head = pending.subdata(in: pending.startIndex..<range.lowerBound)
                let rest = pending.subdata(in: range.upperBound..<pending.endIndex)
                self.respond(to: head, on: connection) { keepAlive in
                    if keepAlive, !complete, error == nil { self.receive(connection, buffer: rest) }
                }
                return
            }
            if complete || error != nil { connection.cancel(); return }
            self.receive(connection, buffer: pending)
        }
    }

    private struct Waiter { let id: Int; let ready: () -> Bool; let answer: (Bool) -> Void }
    private var waiters: [Waiter] = []
    private var nextWaiter = 0
    private(set) var blockedRequests = 0
    private(set) var firstRequest: Double?
    private let started = CACurrentMediaTime()

    private func block(timeout: Double, ready: @escaping () -> Bool, answer: @escaping (Bool) -> Void) {
        if ready() { answer(true); return }
        blockedRequests += 1
        nextWaiter += 1
        let id = nextWaiter
        waiters.append(Waiter(id: id, ready: ready, answer: answer))
        queue.asyncAfter(deadline: .now() + timeout) { [weak self] in
            guard let self, let index = self.waiters.firstIndex(where: { $0.id == id }) else { return }
            self.waiters.remove(at: index).answer(false)
        }
    }

    private func serviceWaiters() {
        let due = waiters.filter { $0.ready() }
        waiters.removeAll { waiter in due.contains { $0.id == waiter.id } }
        due.forEach { $0.answer(true) }
    }

    private func respond(to head: Data, on connection: NWConnection, done: @escaping (Bool) -> Void) {
        let text = String(decoding: head, as: UTF8.self)
        var lines = text.components(separatedBy: "\r\n")
        let requestLine = lines.removeFirst().split(separator: " ")
        var headers: [String: String] = [:]
        for line in lines {
            guard let colon = line.firstIndex(of: ":") else { continue }
            headers[line[..<colon].trimmingCharacters(in: .whitespaces).lowercased()] = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
        }
        lock.lock(); requests += 1; if firstRequest == nil { firstRequest = CACurrentMediaTime() }; lock.unlock()
        guard requestLine.count >= 3 else { send(connection, status: "400 Bad Request", headers: [:], body: Data(), keepAlive: false); done(false); return }
        let method = String(requestLine[0]), version = String(requestLine[2])
        let target = String(requestLine[1]).split(separator: "?", maxSplits: 1).map(String.init)
        let path = target.first ?? "/"
        var query: [String: String] = [:]
        for pair in (target.count > 1 ? target[1] : "").split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1).map(String.init)
            if kv.count == 2 { query[kv[0]] = kv[1] }
        }
        let connectionHeader = headers["connection"]?.lowercased() ?? ""
        let keepAlive = version == "HTTP/1.1" ? connectionHeader != "close" : connectionHeader == "keep-alive"
        let prefix = "/\(store.token)/"
        let head = method == "HEAD"
        guard method == "GET" || head else {
            send(connection, status: method == "OPTIONS" ? "204 No Content" : "405 Method Not Allowed", headers: ["Allow": "GET, HEAD, OPTIONS"],
                 body: Data(), keepAlive: keepAlive)
            done(keepAlive); return
        }
        guard path.hasPrefix(prefix) else { notFound(connection, keepAlive: keepAlive, head: head); done(keepAlive); return }
        let name = String(path.dropFirst(prefix.count))
        let serve = { [weak self] in
            guard let self else { return }
            if let (body, type) = self.store.resource(name) {
                self.serve(body, type: type, range: headers["range"], on: connection, keepAlive: keepAlive, head: head)
            } else {
                self.notFound(connection, keepAlive: keepAlive, head: head)
            }
            done(keepAlive)
        }
        let blockTimeout = 3.0 * Double(max(1, Int((store.partTarget ?? 1).rounded(.up))))
        if store.partTarget != nil, name == "live.m3u8", let msn = query["_HLS_msn"].flatMap(Int.init) {
            let part = query["_HLS_part"].flatMap(Int.init)
            if msn > store.buildingSequence + 1 {
                send(connection, status: "400 Bad Request", headers: [:], body: Data(), keepAlive: keepAlive); done(keepAlive); return
            }
            block(timeout: blockTimeout, ready: { [store] in store.has(msn: msn, part: part) }) { [weak self] ready in
                if ready { serve() } else {
                    self?.send(connection, status: "503 Service Unavailable", headers: ["Retry-After": "1"], body: Data(), keepAlive: keepAlive); done(keepAlive)
                }
            }
            return
        }
        if store.partTarget != nil, let (msn, index) = ShellHLSStore.partName(name), store.resource(name) == nil,
           msn >= store.buildingSequence, msn <= store.buildingSequence + 1 {
            block(timeout: blockTimeout, ready: { [store] in store.has(msn: msn, part: index) }) { _ in serve() }
            return
        }
        serve()
    }

    private func notFound(_ connection: NWConnection, keepAlive: Bool, head: Bool) {
        send(connection, status: "404 Not Found", headers: ["Content-Type": "text/plain"], body: Data("Not found\n".utf8), keepAlive: keepAlive, head: head)
    }

    private func serve(_ body: Data, type: String, range: String?, on connection: NWConnection, keepAlive: Bool, head: Bool) {
        var status = "200 OK"
        var payload = body
        var extra = ["Content-Type": type, "Accept-Ranges": "bytes"]
        if let range, let parsed = Self.byteRange(range, length: body.count) {
            if let (lower, upper) = parsed {
                status = "206 Partial Content"
                payload = body.subdata(in: (body.startIndex + lower)..<(body.startIndex + upper + 1))
                extra["Content-Range"] = "bytes \(lower)-\(upper)/\(body.count)"
            } else {
                send(connection, status: "416 Range Not Satisfiable", headers: ["Content-Range": "bytes */\(body.count)"], body: Data(), keepAlive: keepAlive)
                return
            }
        }
        send(connection, status: status, headers: extra, body: payload, keepAlive: keepAlive, head: head)
    }

    private static func byteRange(_ header: String, length: Int) -> (Int, Int)?? {
        guard header.hasPrefix("bytes="), !header.contains(",") else { return nil }
        let spec = header.dropFirst(6).split(separator: "-", omittingEmptySubsequences: false)
        guard spec.count == 2 else { return nil }
        if spec[0].isEmpty {
            guard let suffix = Int(spec[1]), suffix > 0 else { return .some(nil) }
            return .some((max(0, length - suffix), length - 1))
        }
        guard let lower = Int(spec[0]), lower < length else { return .some(nil) }
        let upper = spec[1].isEmpty ? length - 1 : min(Int(spec[1]) ?? length - 1, length - 1)
        guard upper >= lower else { return .some(nil) }
        return .some((lower, upper))
    }

    private func send(_ connection: NWConnection, status: String, headers: [String: String], body: Data, keepAlive: Bool, head: Bool = false) {
        var lines = ["HTTP/1.1 \(status)"]
        var all = headers
        all["Content-Length"] = "\(body.count)"
        all["Cache-Control"] = "no-cache, no-store, must-revalidate"
        all["Pragma"] = "no-cache"
        all["Access-Control-Allow-Origin"] = "*"
        all["Server"] = "NW-Emuji"
        all["Connection"] = keepAlive ? "keep-alive" : "close"
        if keepAlive { all["Keep-Alive"] = "timeout=30" }
        for key in all.keys.sorted() { lines.append("\(key): \(all[key]!)") }
        var data = Data((lines.joined(separator: "\r\n") + "\r\n\r\n").utf8)
        if !head { data.append(body) }
        lock.lock(); bytesSent += data.count; lock.unlock()
        connection.send(content: data, completion: .contentProcessed { error in
            if !keepAlive || error != nil { connection.cancel() }
        })
    }

    static func lanAddress() -> String? {
        var list: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&list) == 0, let first = list else { return nil }
        defer { freeifaddrs(list) }
        var candidates: [(String, String)] = []
        for pointer in sequence(first: first, next: { $0.pointee.ifa_next }) {
            let entry = pointer.pointee
            guard let address = entry.ifa_addr, address.pointee.sa_family == UInt8(AF_INET),
                  (entry.ifa_flags & UInt32(IFF_UP)) != 0, (entry.ifa_flags & UInt32(IFF_LOOPBACK)) == 0 else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(address, socklen_t(address.pointee.sa_len), &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 else { continue }
            candidates.append((String(cString: entry.ifa_name), String(decoding: host.prefix { $0 != 0 }.map(UInt8.init(bitPattern:)), as: UTF8.self)))
        }
        return candidates.first { $0.0 == "en0" }?.1 ?? candidates.first { $0.0.hasPrefix("en") }?.1 ?? candidates.first?.1
    }
}
