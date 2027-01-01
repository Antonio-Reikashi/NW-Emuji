// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import CoreMedia
import VideoToolbox

protocol ShellStreamPackager: AnyObject, Sendable {
    var configuration: ShellHLSConfiguration { get }
    var failure: String? { get }
    func start() -> Bool
    func stop()
    func encode(_ buffer: CVPixelBuffer, time: Double)
    func statistics() -> ShellPackagerStatistics
}

struct ShellPackagerStatistics {
    var encoded = 0, dropped = 0, encodeMilliseconds = 0.0
    var audioGameFrames: Int64 = 0, audioSilenceFrames: Int64 = 0
    var diagnostics = ""
}

extension ShellHLSPackager: ShellStreamPackager {
    func statistics() -> ShellPackagerStatistics {
        ShellPackagerStatistics(encoded: encodedFrames, dropped: droppedFrames,
                                encodeMilliseconds: encodedFrames > 0 ? encodeMilliseconds / Double(encodedFrames) : 0,
                                audioGameFrames: audioGameFrames, audioSilenceFrames: audioSilenceFrames,
                                diagnostics: "avassetwriter failure=\(failure ?? "-") audioAppendFailures=\(audioAppendFailures) writer=\(writerState)"
                                    + String(format: " audioTimelineLag=%.3f readLag=%.3f", audioTimelineLag / Double(max(1, lagSamples)), readLag / Double(max(1, readSamples))))
    }
}

enum ShellFMP4 {
    static func u8(_ v: UInt8) -> Data { Data([v]) }
    static func u16(_ v: UInt16) -> Data { Data([UInt8(v >> 8), UInt8(v & 0xFF)]) }
    static func u24(_ v: UInt32) -> Data { Data([UInt8((v >> 16) & 0xFF), UInt8((v >> 8) & 0xFF), UInt8(v & 0xFF)]) }
    static func u32(_ v: UInt32) -> Data { Data([UInt8(v >> 24), UInt8((v >> 16) & 0xFF), UInt8((v >> 8) & 0xFF), UInt8(v & 0xFF)]) }
    static func u64(_ v: UInt64) -> Data { u32(UInt32(v >> 32)) + u32(UInt32(v & 0xFFFF_FFFF)) }
    static func box(_ type: String, _ parts: [Data]) -> Data {
        let body = parts.reduce(Data(), +)
        return u32(UInt32(8 + body.count)) + Data(type.utf8) + body
    }
    static func full(_ type: String, version: UInt8 = 0, flags: UInt32 = 0, _ parts: [Data]) -> Data {
        box(type, [u8(version) + u24(flags)] + parts)
    }
    static let matrix = [0x0001_0000, 0, 0, 0, 0x0001_0000, 0, 0, 0, 0x4000_0000].map { u32(UInt32($0)) }.reduce(Data(), +)

    static let aacConfig = Data([0x11, 0x90])

    static func initSegment(avcC: Data, width: Int, height: Int) -> Data {
        let ftyp = box("ftyp", [Data("iso6".utf8), u32(0), Data("iso6".utf8), Data("mp41".utf8), Data("cmfc".utf8)])
        let mvhd = full("mvhd", [u32(0), u32(0), u32(1000), u32(0), u32(0x0001_0000), u16(0x0100), u16(0), u32(0), u32(0),
                                 matrix, Data(count: 24), u32(3)])
        let avc1 = box("avc1", [Data(count: 6), u16(1), u16(0), u16(0), Data(count: 12), u16(UInt16(width)), u16(UInt16(height)),
                                u32(0x0048_0000), u32(0x0048_0000), u32(0), u16(1), Data(count: 32), u16(0x0018), u16(0xFFFF),
                                box("avcC", [avcC]),
                                box("colr", [Data("nclx".utf8), u16(1), u16(1), u16(1), u8(0)]),
                                box("pasp", [u32(1), u32(1)])])
        let esds = full("esds", [
            u8(0x03), u8(25), u16(0), u8(0),
            u8(0x04), u8(17), u8(0x40), u8(0x15), u24(0), u32(128_000), u32(128_000),
            u8(0x05), u8(2), aacConfig,
            u8(0x06), u8(1), u8(0x02),
        ])
        let mp4a = box("mp4a", [Data(count: 6), u16(1), Data(count: 8), u16(2), u16(16), u16(0), u16(0), u32(48_000 << 16), esds])
        let video = trak(id: 1, handler: "vide", timescale: 90_000, width: width, height: height,
                         header: full("vmhd", flags: 1, [u16(0), u16(0), u16(0), u16(0)]), entry: avc1)
        let audio = trak(id: 2, handler: "soun", timescale: 48_000, width: 0, height: 0,
                         header: full("smhd", [u16(0), u16(0)]), entry: mp4a)
        let trex = { (id: UInt32) in full("trex", [u32(id), u32(1), u32(0), u32(0), u32(0)]) }
        return ftyp + box("moov", [mvhd, video, audio, box("mvex", [trex(1), trex(2)])])
    }

    private static func trak(id: UInt32, handler: String, timescale: UInt32, width: Int, height: Int, header: Data, entry: Data) -> Data {
        let tkhd = full("tkhd", flags: 7, [u32(0), u32(0), u32(id), u32(0), u32(0), Data(count: 8), u16(0), u16(0),
                                          u16(handler == "soun" ? 0x0100 : 0), u16(0), matrix, u32(UInt32(width) << 16), u32(UInt32(height) << 16)])
        let mdhd = full("mdhd", [u32(0), u32(0), u32(timescale), u32(0), u16(0x55C4), u16(0)])
        let hdlr = full("hdlr", [u32(0), Data(handler.utf8), Data(count: 12), Data((handler == "vide" ? "VideoHandler" : "SoundHandler").utf8), u8(0)])
        let dinf = box("dinf", [full("dref", [u32(1), full("url ", flags: 1, [])])])
        let stbl = box("stbl", [full("stsd", [u32(1), entry]), full("stts", [u32(0)]), full("stsc", [u32(0)]),
                                full("stsz", [u32(0), u32(0)]), full("stco", [u32(0)])])
        return box("trak", [tkhd, box("mdia", [mdhd, hdlr, box("minf", [header, dinf, stbl])])])
    }

    struct Sample { let data: Data; let duration: UInt32; let sync: Bool }

    static func fragment(sequence: UInt32, video: [Sample], videoTime: UInt64, audio: [Sample], audioTime: UInt64) -> Data {
        func traf(_ id: UInt32, _ samples: [Sample], _ time: UInt64, _ offset: Int32, _ flags: Bool) -> Data {
            var entries = Data()
            for s in samples {
                entries += u32(s.duration) + u32(UInt32(s.data.count))
                if flags { entries += u32(s.sync ? 0x0200_0000 : 0x0101_0000) }
            }
            let trunFlags: UInt32 = 0x000001 | 0x000100 | 0x000200 | (flags ? 0x000400 : 0)
            return box("traf", [full("tfhd", flags: 0x020000, [u32(id)]), full("tfdt", version: 1, [u64(time)]),
                                full("trun", flags: trunFlags, [u32(UInt32(samples.count)), u32(UInt32(bitPattern: offset)), entries])])
        }
        func moof(_ videoOffset: Int32, _ audioOffset: Int32) -> Data {
            var trafs = [Data]()
            if !video.isEmpty { trafs.append(traf(1, video, videoTime, videoOffset, true)) }
            if !audio.isEmpty { trafs.append(traf(2, audio, audioTime, audioOffset, false)) }
            return box("moof", [full("mfhd", [u32(sequence)])] + trafs)
        }
        let size = moof(0, 0).count
        let videoBytes = video.reduce(0) { $0 + $1.data.count }
        let head = moof(Int32(size + 8), Int32(size + 8 + videoBytes))
        return head + box("mdat", video.map(\.data) + audio.map(\.data))
    }
}

final class ShellLLPackager: ShellStreamPackager, @unchecked Sendable {
    let configuration: ShellHLSConfiguration
    private let store: ShellHLSStore
    private let partCut: Double
    private let partTarget: Double
    private let queue = DispatchQueue(label: "nw.airplay.ll", qos: .userInitiated)
    private let stateLock = NSLock()
    private var session: VTCompressionSession?
    private var stopped = false
    private var lastVideoTime = -Double.infinity
    private var nextKeyFrame = -Double.infinity
    private var forceKeyFrame = true
    private(set) var failure: String?
    private var lowLatencyRateControl = false
    private var origin: CMTime?
    private var originAudioFrame: Int64 = 0
    private var held: CMSampleBuffer?
    private var partVideo: [ShellFMP4.Sample] = []
    private var partVideoStart: Int64 = 0
    private var partStart = 0.0, segmentStart = 0.0
    private var segmentParts: [Data] = []
    private var segmentDuration = 0.0
    private var fragmentSequence: UInt32 = 1
    private var lastBuffer: CVPixelBuffer?
    private var audioNext: Int64?
    private var scratch = [Float](repeating: 0, count: 9600 * 2)
    private var fifo: [Float] = []
    private var converter: AVAudioConverter?
    private let pcmFormat = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 48_000, channels: 2, interleaved: true)!
    private let aacFormat = AVAudioFormat(settings: [AVFormatIDKey: kAudioFormatMPEG4AAC, AVSampleRateKey: 48_000, AVNumberOfChannelsKey: 2])!
    private var aacFed: Int64?
    private var aacPackets: Int64 = 0
    private var audioQueue: [(frame: Int64, data: Data)] = []
    private var audioWritten: Int64?
    private var audioTimer: DispatchSourceTimer?
    private var encoded = 0, dropped = 0, encodeTotal = 0.0, gameFrames: Int64 = 0, silenceFrames: Int64 = 0, partsOut = 0

    init(configuration: ShellHLSConfiguration, store: ShellHLSStore, partTarget: Double) {
        self.configuration = configuration
        self.store = store
        partCut = partTarget * 0.86 - 0.002
        self.partTarget = partTarget
    }

    func start() -> Bool {
        let c = configuration
        var created: VTCompressionSession?
        var status = VTCompressionSessionCreate(allocator: nil, width: Int32(c.width), height: Int32(c.height), codecType: kCMVideoCodecType_H264,
                                                encoderSpecification: [kVTVideoEncoderSpecification_EnableLowLatencyRateControl: true] as CFDictionary,
                                                imageBufferAttributes: nil, compressedDataAllocator: nil, outputCallback: nil, refcon: nil,
                                                compressionSessionOut: &created)
        lowLatencyRateControl = status == noErr
        if status != noErr {
            status = VTCompressionSessionCreate(allocator: nil, width: Int32(c.width), height: Int32(c.height), codecType: kCMVideoCodecType_H264,
                                                encoderSpecification: nil, imageBufferAttributes: nil, compressedDataAllocator: nil,
                                                outputCallback: nil, refcon: nil, compressionSessionOut: &created)
        }
        guard status == noErr, let session = created else { failure = "VTCompressionSessionCreate \(status)"; return false }
        func set(_ key: CFString, _ value: Any) { VTSessionSetProperty(session, key: key, value: value as CFTypeRef) }
        set(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue!)
        set(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse!)
        set(kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel)
        set(kVTCompressionPropertyKey_ExpectedFrameRate, c.fps)
        set(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, c.segment)
        set(kVTCompressionPropertyKey_AverageBitRate, c.bitrate)
        set(kVTCompressionPropertyKey_DataRateLimits, [c.bitrate * 3 / 2 / 8, 1] as CFArray)
        VTCompressionSessionPrepareToEncodeFrames(session)
        self.session = session
        store.discardUnfinished()
        let timer = DispatchSource.makeTimerSource(queue: queue)
        timer.schedule(deadline: .now() + 0.005, repeating: 0.005, leeway: .milliseconds(1))
        timer.setEventHandler { [weak self] in self?.pumpAudio(); self?.repeatIfIdle() }
        timer.resume()
        audioTimer = timer
        return true
    }

    func stop() {
        stateLock.lock(); stopped = true; let encoder = session; session = nil; stateLock.unlock()
        audioTimer?.cancel(); audioTimer = nil
        if let encoder { VTCompressionSessionInvalidate(encoder) }
    }

    func encode(_ buffer: CVPixelBuffer, time captured: Double) {
        let time = (captured * 60).rounded() / 60
        stateLock.lock()
        guard !stopped, let session, time > lastVideoTime + 0.001 else { stateLock.unlock(); return }
        lastVideoTime = time
        var key = forceKeyFrame
        if time >= nextKeyFrame { key = true }
        if key {
            forceKeyFrame = false
            nextKeyFrame = (nextKeyFrame.isFinite && time - nextKeyFrame < configuration.segment ? nextKeyFrame : time) + configuration.segment
        }
        stateLock.unlock()
        let box = ShellLLPixelBox(buffer: buffer)
        queue.async { [weak self] in self?.lastBuffer = box.buffer }
        let submitted = CACurrentMediaTime()
        VTCompressionSessionEncodeFrame(session, imageBuffer: buffer, presentationTimeStamp: CMTime(seconds: time, preferredTimescale: 90_000),
                                        duration: .invalid, frameProperties: key ? [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary : nil,
                                        infoFlagsOut: nil) { [weak self] status, _, sample in
            guard let self, status == noErr, let sample else { return }
            let box = ShellLLSampleBox(sample: sample)
            let elapsed = (CACurrentMediaTime() - submitted) * 1000
            self.queue.async { self.handle(box.sample, encodeMilliseconds: elapsed) }
        }
    }

    private func repeatIfIdle() {
        guard let lastBuffer else { return }
        let now = CACurrentMediaTime()
        stateLock.lock(); let idle = !stopped && now - lastVideoTime > 0.042; stateLock.unlock()
        if idle { encode(lastBuffer, time: now) }
    }

    private static func isKeyFrame(_ sample: CMSampleBuffer) -> Bool {
        guard let attachments = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false) as? [[CFString: Any]],
              let first = attachments.first else { return true }
        return !(first[kCMSampleAttachmentKey_NotSync] as? Bool ?? false)
    }

    private func ticks(_ time: CMTime) -> Int64 {
        guard let origin else { return 0 }
        return CMTimeConvertScale(time - origin, timescale: 90_000, method: .roundHalfAwayFromZero).value
    }

    private func handle(_ sample: CMSampleBuffer, encodeMilliseconds elapsed: Double) {
        stateLock.lock(); let ended = stopped; stateLock.unlock()
        if ended { return }
        let key = Self.isKeyFrame(sample)
        let pts = sample.presentationTimeStamp
        if origin == nil {
            guard key, let format = sample.formatDescription,
                  let atoms = CMFormatDescriptionGetExtension(format, extensionKey: kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms) as? [String: Any],
                  let avcC = atoms["avcC"] as? Data else { return }
            origin = pts
            originAudioFrame = Int64((pts.seconds * 48_000).rounded())
            audioNext = originAudioFrame
            audioWritten = originAudioFrame
            partStart = pts.seconds; segmentStart = pts.seconds
            store.setInit(ShellFMP4.initSegment(avcC: avcC, width: configuration.width, height: configuration.height), epoch: configuration.epoch,
                          variant: ShellHLSStore.Variant(codecs: String(format: "avc1.%02X%02X%02X", avcC[1], avcC[2], avcC[3]) + ",mp4a.40.2",
                                                         width: configuration.width, height: configuration.height,
                                                         bandwidth: configuration.bitrate + 160_000, fps: configuration.fps))
        }
        encoded += 1; encodeTotal += elapsed
        if let previous = held {
            let start = ticks(previous.presentationTimeStamp), duration = max(1, ticks(pts) - start)
            if !partVideo.isEmpty, pts.seconds - partStart > partTarget {
                flushPart(until: previous.presentationTimeStamp.seconds)
                partStart = previous.presentationTimeStamp.seconds
            }
            if partVideo.isEmpty { partVideoStart = start }
            partVideo.append(ShellFMP4.Sample(data: Self.bytes(previous), duration: UInt32(duration), sync: Self.isKeyFrame(previous)))
        }
        held = sample
        let time = pts.seconds
        let newSegment = key && time - segmentStart >= configuration.segment * 0.9
        let newPart = newSegment || time - partStart >= partCut
        if newPart, !partVideo.isEmpty {
            flushPart(until: time, closing: newSegment)
            partStart = time
            if newSegment { segmentStart = time }
        }
    }

    private static func bytes(_ sample: CMSampleBuffer) -> Data {
        guard let block = sample.dataBuffer else { return Data() }
        let length = CMBlockBufferGetDataLength(block)
        var data = Data(count: length)
        data.withUnsafeMutableBytes { _ = CMBlockBufferCopyDataBytes(block, atOffset: 0, dataLength: length, destination: $0.baseAddress!) }
        return data
    }

    private func flushPart(until end: Double, closing: Bool = false) {
        let endFrame = Int64((end * 48_000).rounded())
        var audio: [ShellFMP4.Sample] = []
        var audioStart: Int64?
        while let first = audioQueue.first, first.frame < endFrame {
            audioQueue.removeFirst()
            if first.frame < (audioWritten ?? 0) { continue }
            if let start = audioStart, first.frame != start + Int64(audio.count) * 1024 { audioQueue.insert(first, at: 0); break }
            if audioStart == nil { audioStart = first.frame }
            audio.append(ShellFMP4.Sample(data: first.data, duration: 1024, sync: true))
            audioWritten = first.frame + 1024
        }
        let duration = Double(partVideo.reduce(0) { $0 + Int64($1.duration) }) / 90_000
        let fragment = ShellFMP4.fragment(sequence: fragmentSequence, video: partVideo, videoTime: UInt64(max(0, partVideoStart)),
                                          audio: audio, audioTime: UInt64(max(0, (audioStart ?? originAudioFrame) - originAudioFrame)))
        fragmentSequence += 1
        let independent = partVideo.first?.sync ?? false
        partVideo.removeAll()
        segmentParts.append(fragment)
        segmentDuration += duration
        partsOut += 1
        if closing {
            store.add(epoch: configuration.epoch, duration: segmentDuration, data: segmentParts.reduce(Data(), +), start: segmentStart,
                      finalPart: (duration, independent, fragment))
            segmentParts.removeAll()
            segmentDuration = 0
        } else {
            store.addPart(duration: duration, independent: independent, data: fragment)
        }
    }

    private func pumpAudio() {
        var end = 0.0
        let frames = scratch.withUnsafeMutableBufferPointer { NWStreamAudioRead($0.baseAddress!, 9600, &end) }
        guard var next = audioNext else { return }
        if frames > 0 {
            let first = Int64(((end * 48_000) - Double(frames)).rounded())
            var skip = 0
            if first > next + 1920 { feed(silence: first - next); next = first }
            else if first < next - 1920 { skip = Int(next - first) }
            if skip < Int(frames) {
                feed(Array(scratch[(skip * 2)..<(Int(frames) * 2)]))
                next += Int64(Int(frames) - skip)
                gameFrames += Int64(Int(frames) - skip)
            }
        }
        let floor = Int64(((CACurrentMediaTime() - 0.1) * 48_000).rounded())
        if next < floor { let gap = min(floor - next, 480_000); feed(silence: gap); next += gap }
        audioNext = next
    }

    private func feed(silence count: Int64) {
        silenceFrames += count
        var left = count
        while left > 0 {
            let piece = min(left, 48_000)
            feed([Float](repeating: 0, count: Int(piece) * 2))
            left -= piece
        }
    }

    private func feed(_ samples: [Float]) {
        if aacFed == nil { aacFed = audioNext }
        fifo.append(contentsOf: samples)
        while fifo.count >= 2048 {
            encodeAAC(Array(fifo[0..<2048]))
            fifo.removeFirst(2048)
        }
    }

    private func encodeAAC(_ chunk: [Float]) {
        if converter == nil {
            converter = AVAudioConverter(from: pcmFormat, to: aacFormat)
            converter?.bitRate = 128_000
        }
        guard let converter, let start = aacFed, let pcm = AVAudioPCMBuffer(pcmFormat: pcmFormat, frameCapacity: 1024) else { return }
        pcm.frameLength = 1024
        chunk.withUnsafeBufferPointer { pcm.floatChannelData![0].update(from: $0.baseAddress!, count: 2048) }
        let output = AVAudioCompressedBuffer(format: aacFormat, packetCapacity: 4, maximumPacketSize: max(converter.maximumOutputPacketSize, 1536))
        var provided = false
        var error: NSError?
        converter.convert(to: output, error: &error) { _, status in
            if provided { status.pointee = .noDataNow; return nil }
            provided = true; status.pointee = .haveData; return pcm
        }
        guard let descriptions = output.packetDescriptions else { return }
        for index in 0..<Int(output.packetCount) {
            let d = descriptions[index]
            let frame = start + aacPackets * 1024 - 2112
            aacPackets += 1
            guard frame >= originAudioFrame else { continue }
            audioQueue.append((frame, Data(bytes: output.data.advanced(by: Int(d.mStartOffset)), count: Int(d.mDataByteSize))))
        }
    }

    func statistics() -> ShellPackagerStatistics {
        ShellPackagerStatistics(encoded: encoded, dropped: dropped, encodeMilliseconds: encoded > 0 ? encodeTotal / Double(encoded) : 0,
                                audioGameFrames: gameFrames, audioSilenceFrames: silenceFrames,
                                diagnostics: "ll-hls failure=\(failure ?? "-") lowLatencyRateControl=\(lowLatencyRateControl) parts=\(partsOut) partCut=\(partCut)")
    }
}

private struct ShellLLPixelBox: @unchecked Sendable { let buffer: CVPixelBuffer }
private struct ShellLLSampleBox: @unchecked Sendable { let sample: CMSampleBuffer }
