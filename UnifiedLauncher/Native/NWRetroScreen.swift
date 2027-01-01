// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation
import Metal
import QuartzCore
import UIKit

struct NWRetroLook: Codable, Equatable {
    enum Sharpness: Int, Codable, CaseIterable { case sharp, exact, smoothEdges, soft }
    enum Surface: Int, Codable, CaseIterable { case plain, lcd, crt, tube }
    enum Upscale: Int, Codable, CaseIterable { case off, light, full }
    enum Shades: Int, Codable, CaseIterable { case grey, green, pocket }
    var sharpness: Sharpness = .sharp
    var surface: Surface = .plain
    var strength = 0.6
    var upscale: Upscale = .off
    var resolution = 1
    var shades: Shades = .grey
    var screenColours = false
    var blendFrames = false
    var televisionShape = true
    var wholeSteps = false
    var frameGen = 0

    init() {}

    init(from decoder: Decoder) throws {
        let box = try decoder.container(keyedBy: CodingKeys.self)
        func read<Value: Decodable>(_ key: CodingKeys, _ value: Value) -> Value { (try? box.decodeIfPresent(Value.self, forKey: key)) ?? value }
        sharpness = read(.sharpness, sharpness)
        surface = read(.surface, surface)
        strength = min(1, max(0.1, read(.strength, strength)))
        upscale = read(.upscale, upscale)
        resolution = read(.resolution, resolution)
        shades = read(.shades, shades)
        screenColours = read(.screenColours, screenColours)
        blendFrames = read(.blendFrames, blendFrames)
        televisionShape = read(.televisionShape, televisionShape)
        wholeSteps = read(.wholeSteps, wholeSteps)
        frameGen = min(4, max(0, read(.frameGen, frameGen)))
    }

    static func handheld(_ system: GameSystem) -> Bool { [.gb, .gbc, .gba, .gg, .ws, .wsc, .nds].contains(system) }
    static func polygons(_ system: GameSystem) -> Bool { resolutions(system).count > 1 }

    static func resolutions(_ system: GameSystem) -> [Int] {
        switch system {
        case .ps1, .nds: [1, 2, 4]
#if NW_NATIVE_N64
        case .n64: [1, 2, 4]
#endif
        default: [1]
        }
    }

    static func stretchable(_ system: GameSystem) -> Bool { !handheld(system) && system != .ps1 && system != .n64 }

    static func aspect(_ system: GameSystem, _ size: CGSize, television: Bool) -> CGFloat {
        if system.isComputer, !television {
            let width = size.width > 480 ? size.width / 2 : size.width, height = size.height > 300 ? size.height / 2 : size.height
            return width / max(1, height)
        }
        return handheld(system) || (stretchable(system) && !television) ? size.width / max(1, size.height) : 4.0 / 3.0
    }

    static func drawnSize(_ system: GameSystem) -> (width: Int, height: Int) {
        switch system {
        case .gb, .gbc, .gg: (160, 144)
        case .gba: (240, 160)
        case .snes, .md: (system == .md ? 320 : 256, 224)
        case .nes: (256, 240)
        case .sms, .msx, .sg1000: (256, 192)
        case .msx2: (256, 212)
        case .pce, .sgx: (256, 224)
        case .ws, .wsc: (224, 144)
        case .a26: (160, 192)
        case .nds: (256, 192)
        case .ps1, .n64: (320, 240)
        case .c64, .cpc: (system == .cpc ? 384 : 320, system == .cpc ? 272 : 200)
        case .amiga: (320, 256)
        case .zx: (256, 192)
        }
    }

    static func standard(_ system: GameSystem) -> NWRetroLook {
        var look = NWRetroLook()
        look.screenColours = handheld(system) && system != .gb
        look.blendFrames = [.gb, .gbc].contains(system)
        return look
    }

    private static func key(_ system: GameSystem) -> String { "nw.retro.look." + system.rawValue }
    private static func key(game: String) -> String { "nw.retro.look.game." + game }

    private static func stored(_ key: String) -> NWRetroLook? {
        let value = UserDefaults.standard.object(forKey: key)
        let group = (value as? [String: Any]).flatMap { try? JSONSerialization.data(withJSONObject: $0) }
        let data = group ?? (value as? String).map { Data($0.utf8) } ?? value as? Data
        return data.flatMap { try? JSONDecoder().decode(NWRetroLook.self, from: $0) }
    }
    private static func store(_ look: NWRetroLook?, _ key: String) {
        guard let look else { UserDefaults.standard.removeObject(forKey: key); return }
        guard let data = try? JSONEncoder().encode(look), let group = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        UserDefaults.standard.set(group, forKey: key)
    }

    static func console(_ system: GameSystem) -> NWRetroLook {
        stored(key(system)) ?? standard(system)
    }
    static func setConsole(_ look: NWRetroLook, _ system: GameSystem) {
        store(look, key(system))
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func game(_ id: String) -> NWRetroLook? {
        stored(key(game: id))
    }
    static func setGame(_ look: NWRetroLook?, _ id: String) {
        store(look, key(game: id))
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func current(_ system: GameSystem, game id: String) -> NWRetroLook { game(id) ?? console(system) }
    static let changed = Notification.Name("NWRetroLookChanged")

    func cooler() -> NWRetroLook {
        var look = self
        look.resolution = 1
        look.upscale = .off
        return look
    }

    func drawn(_ system: GameSystem) -> Int { Self.resolutions(system).last { $0 <= max(1, resolution) } ?? 1 }
}

final class NWRetroPicture: UIView {
    let system: GameSystem
    let screens: [NWRetroScreen]
    var look: NWRetroLook { didSet { for screen in screens { screen.look = look } } }
    var measured = false { didSet { for screen in screens { screen.measured = measured } } }
    var rate = 50.0 { didSet { if rate != oldValue, rate > 1 { for screen in screens { screen.rate = rate } } } }
    var image: UIImage? {
        didSet {
            for screen in screens { screen.image = image }
            guard measured, look.frameGen != 0 else { return }
            NWRetroFrames.noteGame(screens.contains { $0.changed }, generated: screens.contains { $0.generated })
        }
    }
    var lowerFirst = false { didSet { if lowerFirst != oldValue { setNeedsLayout() } } }
    var large = false { didSet { if large != oldValue { setNeedsLayout() } } }

    init(system: GameSystem, look: NWRetroLook) {
        self.system = system
        self.look = look
        screens = (0..<(system == .nds ? 2 : 1)).map { _ in NWRetroScreen() }
        super.init(frame: .zero)
        for (index, screen) in screens.enumerated() {
            screen.system = system
            screen.part = index
            screen.parts = screens.count
            screen.look = look
            screen.clipsToBounds = true
            screen.layer.cornerCurve = .continuous
            addSubview(screen)
        }
        backgroundColor = .clear
        isUserInteractionEnabled = false
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    var corner: CGFloat = 0 { didSet { for screen in screens { screen.layer.cornerRadius = corner } } }
    var touch: CGRect { screens.count == 2 ? ShellSessionLayout.ndsScreens(frame, lowerFirst: lowerFirst, large: large).lower : .zero }

    func aspect(fallback: CGFloat) -> CGFloat { screens[0].aspect(fallback: fallback) }

    override var alpha: CGFloat { didSet { for screen in screens { screen.alpha = alpha } } }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard screens.count == 2 else { screens[0].frame = bounds; return }
        let places = ShellSessionLayout.ndsScreens(bounds, lowerFirst: lowerFirst, large: large)
        screens[0].frame = places.upper
        screens[1].frame = places.lower
    }
}

final class NWRetroScreen: UIView {
    var look = NWRetroLook() { didSet { if look != oldValue { repaint() } } }
    var system: GameSystem = .gb
    var part = 0, parts = 1
    var image: UIImage? { didSet { draw(image, arrived: true) } }
    private(set) var changed = false
    var generated: Bool { frames?.generated ?? false }
    private var frames: NWRetroFrames?
    var measured = false
    var rate = 50.0
    private var timeline = NWRetroTimeline()
    private var shown = NWRetroShown()
    private var link: CADisplayLink?
    private var linkRate: Float = 0
    private var paired = false
    private var shownPhase = -1.0
    private var paced: Bool { system.isComputer && look.frameGen != 0 }

    override class var layerClass: AnyClass { CAMetalLayer.self }
    private var metal: CAMetalLayer { layer as! CAMetalLayer }
    private static let device = MTLCreateSystemDefaultDevice()
    private static let library = device.flatMap { try? $0.makeLibrary(source: shader, options: nil) }
    private static func pipeline(_ name: String, _ format: MTLPixelFormat) -> MTLRenderPipelineState? {
        guard let device, let library, let vertex = library.makeFunction(name: "nwRetroVertex"), let fragment = library.makeFunction(name: name) else { return nil }
        let description = MTLRenderPipelineDescriptor()
        description.vertexFunction = vertex
        description.fragmentFunction = fragment
        description.colorAttachments[0].pixelFormat = format
        return try? device.makeRenderPipelineState(descriptor: description)
    }
    private static let present = pipeline("nwRetroFragment", .bgra8Unorm)
    private static let mixing = pipeline("nwRetroMix", .rgba8Unorm)
    private static let tracing = pipeline("nwRetroTrace", .rgba8Uint)
    private static let rebuilding = pipeline("nwRetroRebuild", .rgba8Unorm)
    private static let refining = pipeline("nwRetroRefine", .rgba8Unorm)
    private lazy var queue = Self.device?.makeCommandQueue()
    private var current: MTLTexture?, previous: MTLTexture?
    private var mixed: MTLTexture?, traced: MTLTexture?, rebuilt: MTLTexture?
    private var uploaded: CGImage?, uploadedBytes: CFData?

    override init(frame: CGRect) {
        super.init(frame: frame)
        metal.device = Self.device
        metal.pixelFormat = .bgra8Unorm
        metal.framebufferOnly = true
        backgroundColor = .black
        metal.isOpaque = true
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard bounds.width > 0, bounds.height > 0 else { return }
        let scale = window?.screen.scale ?? UIScreen.main.scale
        metal.contentsScale = scale
        metal.drawableSize = CGSize(width: bounds.width * scale, height: bounds.height * scale)
        draw(image)
    }

    private func repaint() {
        if look.upscale == .off { mixed = nil; traced = nil; rebuilt = nil }
        draw(image)
    }

    func aspect(fallback: CGFloat) -> CGFloat {
        guard let image else { return fallback }
        if system.isComputer, look.televisionShape { return fallback }
        return NWRetroLook.aspect(system, image.size, television: look.televisionShape)
    }

    private func texture(for image: CGImage) -> MTLTexture? {
        changed = false
        if image === uploaded, let current { return current }
        guard let device = Self.device, let data = image.dataProvider?.data, let bytes = CFDataGetBytePtr(data),
              image.bitsPerPixel == 32, CFDataGetLength(data) >= image.bytesPerRow * image.height else { return nil }
        let width = image.width, height = image.height / parts
        let offset = part * height * image.bytesPerRow
        if parts > 1, look.frameGen != 0, let current, current.width == width, current.height == height,
           let uploadedBytes, CFDataGetLength(uploadedBytes) == CFDataGetLength(data), let before = CFDataGetBytePtr(uploadedBytes),
           memcmp(before + offset, bytes + offset, height * image.bytesPerRow) == 0 {
            uploaded = image
            self.uploadedBytes = data
            return current
        }
        var target = previous
        if target == nil || target!.width != width || target!.height != height {
            let description = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: width, height: height, mipmapped: false)
            description.usage = .shaderRead
            target = device.makeTexture(descriptor: description)
        }
        target?.replace(region: MTLRegionMake2D(0, 0, width, height), mipmapLevel: 0, withBytes: bytes + offset, bytesPerRow: image.bytesPerRow)
        previous = current
        current = target
        if previous == nil || previous!.width != width || previous!.height != height { previous = target }
        uploaded = image
        uploadedBytes = data
        changed = true
        return target
    }

    private func canvas(_ held: inout MTLTexture?, _ width: Int, _ height: Int, _ format: MTLPixelFormat) -> MTLTexture? {
        if let held, held.width == width, held.height == height { return held }
        let description = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: format, width: width, height: height, mipmapped: false)
        description.usage = [.shaderRead, .renderTarget]
        description.storageMode = .private
        held = Self.device?.makeTexture(descriptor: description)
        return held
    }

    private func paint(_ commands: MTLCommandBuffer, _ pipeline: MTLRenderPipelineState?, into target: MTLTexture, from sources: [MTLTexture], _ uniforms: inout Uniforms) -> Bool {
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = target
        pass.colorAttachments[0].loadAction = .dontCare
        pass.colorAttachments[0].storeAction = .store
        guard let pipeline, let encoder = commands.makeRenderCommandEncoder(descriptor: pass) else { return false }
        encoder.setRenderPipelineState(pipeline)
        for (index, source) in sources.enumerated() { encoder.setFragmentTexture(source, index: index) }
        encoder.setFragmentBytes(&uniforms, length: MemoryLayout<Uniforms>.stride, index: 0)
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        encoder.endEncoding()
        return true
    }

    private func upscale(_ frame: MTLTexture, _ commands: MTLCommandBuffer, _ uniforms: inout Uniforms) -> MTLTexture? {
        var source = frame
        if uniforms.blend > 0, let previous, let target = canvas(&mixed, frame.width, frame.height, .rgba8Unorm) {
            guard paint(commands, Self.mixing, into: target, from: [frame, previous], &uniforms) else { return nil }
            source = target
        }
        let room = min(uniforms.target.x / Float(frame.width), uniforms.target.y / Float(frame.height))
        if NWRetroLook.polygons(system) {
            guard room > 1.05 else { return nil }
            let width = Int(uniforms.target.x * uniforms.fit.x), height = Int(uniforms.target.y * uniforms.fit.y)
            guard let target = canvas(&rebuilt, width, height, .rgba8Unorm),
                  paint(commands, Self.refining, into: target, from: [source], &uniforms) else { return nil }
            return target
        }
        let steps = min(8, max(2, Int(room.rounded(.up))), 4096 / max(frame.width, frame.height))
        guard steps >= 2, let marks = canvas(&traced, frame.width, frame.height, .rgba8Uint),
              paint(commands, Self.tracing, into: marks, from: [source], &uniforms),
              let target = canvas(&rebuilt, frame.width * steps, frame.height * steps, .rgba8Unorm),
              paint(commands, Self.rebuilding, into: target, from: [source, marks], &uniforms) else { return nil }
        return target
    }

    private func native(_ frame: MTLTexture) -> SIMD2<Float> {
        var size = SIMD2(Float(frame.width), Float(frame.height))
        if system == .nds {
            let scale = max(1, min(size.x / 256, size.y / 192).rounded(.down))
            return size / scale
        }
        if system.isComputer {
            if size.y > 300 { size.y /= 2 }
            if size.x > 480 { size.x /= 2 }
            return size
        }
        while size.y > 300 { size /= 2 }
        return size
    }

    private func receive(_ image: CGImage) {
        guard let queue, let frame = texture(for: image) else { return }
        timeline.tick = 1 / rate
        timeline.arrive(changed: changed, at: CACurrentMediaTime())
        if changed {
            if frames == nil { frames = NWRetroFrames() }
            if let commands = queue.makeCommandBuffer() {
                paired = frames?.push(frame, commands: commands) ?? false
                commands.commit()
            }
            shown.game()
            shownPhase = -1
        }
        let wanted: Float = look.frameGen == ShellFrameGenMode.to120.rawValue ? 120 : 60
        if link == nil {
            let made = CADisplayLink(target: NWRetroRefresh(self), selector: #selector(NWRetroRefresh.tick(_:)))
            made.add(to: .main, forMode: .common)
            link = made
            linkRate = 0
        }
        if linkRate != wanted {
            linkRate = wanted
            link?.preferredFrameRateRange = CAFrameRateRange(minimum: wanted == 120 ? 80 : 48, maximum: wanted, preferred: wanted)
        }
        link?.isPaused = false
    }

    fileprivate func refresh(_ time: CFTimeInterval) {
        guard paced else { endPace(); return }
        guard CACurrentMediaTime() - timeline.last < 0.15 else {
            link?.isPaused = true
            present(nil)
            return
        }
        let phase = timeline.phase(at: time)
        guard phase != shownPhase else { return }
        shownPhase = phase
        present(phase)
        guard measured, shown.extra() else { return }
        NWRetroFrames.noteGame(false, generated: true)
    }

    private func present(_ phase: Double?) {
        guard bounds.width > 0, alpha > 0, let current, let queue, Self.present != nil,
              let drawable = metal.nextDrawable(), let commands = queue.makeCommandBuffer() else { return }
        let made = phase.flatMap { paired ? frames?.picture(at: Float($0), commands: commands) : nil }
        show(made ?? current, drawable, commands)
    }

    private func endPace() {
        link?.invalidate()
        link = nil
        timeline.reset()
        shown.reset()
        paired = false
        shownPhase = -1
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window == nil { endPace() }
    }

    private func draw(_ image: UIImage?, arrived: Bool = false) {
        if paced, !NWRetroFrames.suspended() {
            guard arrived, let cg = image?.cgImage else { present(nil); return }
            receive(cg)
            return
        }
        if link != nil { endPace(); frames = nil }
        guard let cg = image?.cgImage, bounds.width > 0, alpha > 0, let queue, Self.present != nil,
              var frame = texture(for: cg), let drawable = metal.nextDrawable(), let commands = queue.makeCommandBuffer() else { return }
        if look.frameGen == 0 {
            frames = nil
        } else if arrived {
            if frames == nil { frames = NWRetroFrames() }
            if let made = frames?.next(frame, changed: changed, to30: look.frameGen == 2, commands: commands) { frame = made }
        }
        show(frame, drawable, commands)
    }

    private func show(_ frame: MTLTexture, _ drawable: CAMetalDrawable, _ commands: MTLCommandBuffer) {
        let handheld = NWRetroLook.handheld(system)
        let native = native(frame)
        let target = SIMD2(Float(drawable.texture.width), Float(drawable.texture.height))
        var fit = SIMD2<Float>(1, 1)
        if look.wholeSteps, system != .nds {
            let steps = (min(target.x / native.x, target.y / native.y) + 0.001).rounded(.down)
            if handheld || (NWRetroLook.stretchable(system) && !look.televisionShape) { if steps >= 1 { fit = native * steps / target } }
            else {
                let rows = (target.y / native.y + 0.001).rounded(.down)
                if rows >= 1 { let share = rows * native.y / target.y; fit = SIMD2(share, share) }
            }
        }
        var uniforms = Uniforms(source: SIMD2(Float(frame.width), Float(frame.height)), target: target, native: native, fit: fit,
                                sharpness: Int32(look.sharpness.rawValue), surface: Int32(look.surface.rawValue),
                                colours: colours, blend: look.blendFrames && handheld && look.frameGen == 0 ? 0.5 : 0,
                                strength: Float(look.strength), upscale: Int32(look.upscale.rawValue), rebuilt: 0)
        var sources = [frame, previous ?? frame]
        if look.upscale != .off, let result = upscale(frame, commands, &uniforms) {
            uniforms.rebuilt = 1
            uniforms.blend = 0
            sources = [result, result]
        }
        guard paint(commands, Self.present, into: drawable.texture, from: sources, &uniforms) else { return }
        commands.present(drawable)
        commands.commit()
    }

    private var colours: Int32 {
        if system == .gb { return look.shades == .grey ? 0 : look.shades == .green ? 3 : 4 }
        guard look.screenColours, NWRetroLook.handheld(system) else { return 0 }
        return system == .nds ? 2 : 1
    }

    private struct Uniforms {
        var source: SIMD2<Float>
        var target: SIMD2<Float>
        var native: SIMD2<Float>
        var fit: SIMD2<Float>
        var sharpness: Int32
        var surface: Int32
        var colours: Int32
        var blend: Float
        var strength: Float
        var upscale: Int32
        var rebuilt: Int32
    }

    private static let shader = """
    #include <metal_stdlib>
    using namespace metal;

    struct Uniforms {
        float2 source; float2 target; float2 native; float2 fit;
        int sharpness; int surface; int colours; float blend; float strength; int upscale; int rebuilt;
    };
    struct Varying { float4 position [[position]]; float2 uv; };

    constexpr sampler nearestPixel(filter::nearest, address::clamp_to_edge);
    constexpr sampler blended(filter::linear, address::clamp_to_edge);

    vertex Varying nwRetroVertex(uint id [[vertex_id]]) {
        float2 corner = float2((id << 1) & 2, id & 2);
        Varying out;
        out.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
        out.uv = float2(corner.x, 1.0 - corner.y);
        return out;
    }

    static float4 pixelAt(texture2d<float> t, float2 p, float2 size) {
        return t.sample(nearestPixel, (clamp(p, float2(0.0), size - 1.0) + 0.5) / size);
    }

    static bool same(float4 a, float4 b) { return all(abs(a.rgb - b.rgb) < 0.004); }

    static float gap(float3 a, float3 b) {
        float3 d = a - b;
        float light = dot(d, float3(0.299, 0.587, 0.114));
        return abs(light) + 0.35 * abs(d.b - light) + 0.35 * abs(d.r - light);
    }
    static bool alike(float3 a, float3 b) { return gap(a, b) < 0.055; }

    fragment float4 nwRetroMix(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]],
                               texture2d<float> before [[texture(1)]], constant Uniforms& u [[buffer(0)]]) {
        return mix(frame.sample(nearestPixel, in.uv), before.sample(nearestPixel, in.uv), u.blend);
    }

    fragment uint4 nwRetroTrace(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]], constant Uniforms& u [[buffer(0)]]) {
        float2 cell = floor(in.uv * u.source);
        uint4 marks = uint4(0);
        float3 near[25];
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 5; x++) { near[y * 5 + x] = pixelAt(frame, cell + float2(x - 2, y - 2), u.source).rgb; }
        }
        for (int corner = 0; corner < 4; corner++) {
            int sx = (corner & 1) ? 1 : -1, sy = (corner & 2) ? 5 : -5;
            float3 centre = near[12], side = near[12 + sx], below = near[12 + sy], far = near[12 + sx + sy];
            if (alike(centre, side) || alike(centre, below)) { continue; }
            float3 above = near[12 - sy], behind = near[12 - sx], sideAbove = near[12 + sx - sy], belowBehind = near[12 + sy - sx];
            float3 side2 = near[12 + 2 * sx], below2 = near[12 + 2 * sy], farSide = near[12 + 2 * sx + sy], farBelow = near[12 + sx + 2 * sy];
            float cut = gap(centre, sideAbove) + gap(centre, belowBehind) + gap(far, side2) + gap(far, below2) + 4.0 * gap(side, below);
            float keep = gap(below, behind) + gap(below, farBelow) + gap(side, farSide) + gap(side, above) + 4.0 * gap(centre, far);
            if (cut >= keep) { continue; }
            bool open = (!alike(side, above) && !alike(side, sideAbove)) || (!alike(below, behind) && !alike(below, belowBehind))
                || (alike(centre, far) && ((!alike(side, side2) && !alike(side, farSide)) || (!alike(below, below2) && !alike(below, farBelow))))
                || alike(centre, belowBehind) || alike(centre, sideAbove);
            if (!open) { continue; }
            uint mark = 1;
            float flat = gap(side, belowBehind), tall = gap(below, sideAbove);
            if (2.0 * flat <= tall && !alike(centre, belowBehind) && !alike(behind, belowBehind)) { mark |= 2; }
            if (2.0 * tall <= flat && !alike(centre, sideAbove) && !alike(above, sideAbove)) { mark |= 4; }
            if (gap(centre, side) <= gap(centre, below)) { mark |= 8; }
            marks[corner] = mark;
        }
        return marks;
    }

    fragment float4 nwRetroRebuild(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]],
                                   texture2d<uint> trace [[texture(1)]], constant Uniforms& u [[buffer(0)]]) {
        float2 p = in.uv * u.source, cell = floor(p), q = p - cell - 0.5;
        float edge = 0.7 * max(fwidth(p.x), fwidth(p.y));
        uint4 marks = trace.read(uint2(clamp(cell, float2(0.0), u.source - 1.0)));
        float3 color = pixelAt(frame, cell, u.source).rgb;
        for (int corner = 0; corner < 4; corner++) {
            uint mark = marks[corner];
            if (mark == 0) { continue; }
            float2 side = float2((corner & 1) ? 1.0 : -1.0, (corner & 2) ? 1.0 : -1.0);
            float2 at = 0.5 + q * side;
            float cover = smoothstep(-edge, edge, at.x + at.y - 1.5);
            if (u.upscale > 1) {
                if (mark & 2) { cover = max(cover, smoothstep(-edge, edge, at.y + 0.5 * at.x - 1.0)); }
                if (mark & 4) { cover = max(cover, smoothstep(-edge, edge, at.x + 0.5 * at.y - 1.0)); }
            }
            float2 other = (mark & 8) ? float2(side.x, 0.0) : float2(0.0, side.y);
            color = mix(color, pixelAt(frame, cell + other, u.source).rgb, cover);
        }
        return float4(color, 1.0);
    }

    fragment float4 nwRetroRefine(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]], constant Uniforms& u [[buffer(0)]]) {
        float2 p = in.uv * u.source - 0.5, base = floor(p), f = p - base;
        float3 tap[16];
        float light[16];
        for (int i = 0; i < 16; i++) {
            tap[i] = pixelAt(frame, base + float2(i % 4 - 1, i / 4 - 1), u.source).rgb;
            light[i] = dot(tap[i], float3(0.299, 0.587, 0.114));
        }
        float xx = 0.0, yy = 0.0, xy = 0.0;
        for (int y = 0; y < 2; y++) {
            for (int x = 0; x < 2; x++) {
                int c = (y + 1) * 4 + x + 1;
                float weight = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
                float2 slope = float2(light[c + 1] - light[c - 1], light[c + 4] - light[c - 4]);
                xx += weight * slope.x * slope.x; yy += weight * slope.y * slope.y; xy += weight * slope.x * slope.y;
            }
        }
        float spread = sqrt((xx - yy) * (xx - yy) + 4.0 * xy * xy);
        float strong = 0.5 * (xx + yy + spread);
        float2 across = abs(xy) > 1e-6 ? normalize(float2(strong - yy, xy)) : (xx >= yy ? float2(1.0, 0.0) : float2(0.0, 1.0));
        float directed = clamp(spread / (xx + yy + 1e-4), 0.0, 1.0) * smoothstep(0.0004, 0.01, strong);
        float along = mix(1.0, 0.55, directed), over = mix(1.0, 1.15, directed);
        float3 sum = float3(0.0);
        float total = 0.0;
        for (int i = 0; i < 16; i++) {
            float2 d = float2(i % 4 - 1, i / 4 - 1) - f;
            float2 r = float2(dot(d, across) * over, dot(d, float2(-across.y, across.x)) * along);
            float reach = min(dot(r, r), 4.0);
            float window = 1.0 - 0.25 * reach, core = 1.0 - 0.4 * reach;
            float weight = (1.5625 * core * core - 0.5625) * window * window;
            sum += tap[i] * weight;
            total += weight;
        }
        float3 low = min(min(tap[5], tap[6]), min(tap[9], tap[10])), high = max(max(tap[5], tap[6]), max(tap[9], tap[10]));
        return float4(clamp(sum / max(total, 1e-4), low, high), 1.0);
    }

    static float4 picture(texture2d<float> t, float2 uv, constant Uniforms& u) {
        if (u.rebuilt != 0) {
            float4 c = t.sample(blended, uv);
            float2 size = float2(t.get_width(), t.get_height());
            float amount = u.upscale > 1 ? 0.55 : 0.25;
            float2 one = 1.0 / size;
            float3 n = t.sample(blended, uv - float2(0.0, one.y)).rgb, s = t.sample(blended, uv + float2(0.0, one.y)).rgb;
            float3 w = t.sample(blended, uv - float2(one.x, 0.0)).rgb, e = t.sample(blended, uv + float2(one.x, 0.0)).rgb;
            float3 low = min(c.rgb, min(min(n, s), min(w, e))), high = max(c.rgb, max(max(n, s), max(w, e)));
            float3 room = sqrt(clamp(min(low, 1.0 - high) / max(high, 1e-3), 0.0, 1.0));
            float3 k = -room * amount * 0.2;
            return float4(clamp((c.rgb + k * (n + s + w + e)) / (1.0 + 4.0 * k), 0.0, 1.0), 1.0);
        }
        float2 p = uv * u.source;
        float2 scale = u.target * u.fit / u.source;
        if (u.sharpness == 3 || min(scale.x, scale.y) < 1.0) { return t.sample(blended, uv); }
        if (u.sharpness == 1) { return pixelAt(t, floor(p), u.source); }
        if (u.sharpness == 2) {
            float2 cell = floor(p), q = p - cell - 0.5;
            float4 c = pixelAt(t, cell, u.source);
            float2 side = sign(q);
            float4 h = pixelAt(t, cell + float2(side.x, 0.0), u.source);
            float4 v = pixelAt(t, cell + float2(0.0, side.y), u.source);
            float4 oh = pixelAt(t, cell - float2(side.x, 0.0), u.source);
            float4 ov = pixelAt(t, cell - float2(0.0, side.y), u.source);
            float4 d = pixelAt(t, cell + side, u.source);
            if (same(h, v) && !same(h, c) && !same(oh, ov) && !same(d, c)) {
                float beyond = abs(q.x) + abs(q.y) - 0.5;
                float edge = 0.5 / max(min(scale.x, scale.y), 1.0);
                return mix(c, h, smoothstep(-edge, edge, beyond));
            }
            return c;
        }
        float2 base = floor(p - 0.5);
        float2 f = clamp((p - 0.5 - base - 0.5) * scale + 0.5, 0.0, 1.0);
        return t.sample(blended, (base + 0.5 + f) / u.source);
    }

    static float3 shaded(float3 rgb, constant float3 (&tones)[4]) {
        float level = clamp(dot(rgb, float3(0.299, 0.587, 0.114)), 0.0, 1.0) * 3.0;
        int low = min(int(level), 2);
        return mix(tones[low], tones[low + 1], level - float(low));
    }
    constant float3 greenTones[4] = {float3(0.10, 0.19, 0.12), float3(0.24, 0.38, 0.20), float3(0.48, 0.58, 0.22), float3(0.66, 0.72, 0.28)};
    constant float3 pocketTones[4] = {float3(0.10, 0.11, 0.09), float3(0.33, 0.35, 0.29), float3(0.57, 0.60, 0.50), float3(0.80, 0.83, 0.70)};

    fragment float4 nwRetroFragment(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]],
                                    texture2d<float> before [[texture(1)]], constant Uniforms& u [[buffer(0)]]) {
        float2 uv = (in.uv - 0.5) / u.fit + 0.5;
        float shown = all(uv >= 0.0) && all(uv <= 1.0) ? 1.0 : 0.0;
        if (u.surface == 3) {
            float2 c = uv * 2.0 - 1.0;
            c *= 1.0 + u.strength * float2(0.035, 0.05) * c.yx * c.yx;
            float2 rim = 1.0 - smoothstep(1.0 - 3.0 / (u.target * u.fit), float2(1.0), abs(c));
            uv = c * 0.5 + 0.5;
            shown *= rim.x * rim.y;
        }
        if (shown <= 0.0) { return float4(0.0, 0.0, 0.0, 1.0); }
        float4 color = picture(frame, uv, u);
        if (u.blend > 0.0) { color = mix(color, picture(before, uv, u), u.blend); }
        float3 rgb = color.rgb;
        if (u.colours == 1 || u.colours == 2) {
            float3 linear = pow(rgb, u.colours == 1 ? 2.3 : 2.2);
            bool reflective = u.colours == 1;
            float3 r = reflective ? float3(0.80, 0.12, 0.08) : float3(0.92, 0.05, 0.03);
            float3 g = reflective ? float3(0.15, 0.70, 0.15) : float3(0.06, 0.88, 0.06);
            float3 b = reflective ? float3(0.05, 0.20, 0.75) : float3(0.02, 0.07, 0.91);
            rgb = pow(clamp(float3(dot(r, linear), dot(g, linear), dot(b, linear)), 0.0, 1.0), 1.0 / 2.2);
        } else if (u.colours == 3) {
            rgb = shaded(rgb, greenTones);
        } else if (u.colours == 4) {
            rgb = shaded(rgb, pocketTones);
        }
        float2 scale = u.target * u.fit / u.native;
        if (u.surface == 1 && min(scale.x, scale.y) >= 3.0) {
            float2 q = fract(uv * u.native);
            float2 near = min(q, 1.0 - q) * scale;
            float seam = 1.0 - smoothstep(0.0, 1.0, min(near.x, near.y));
            rgb *= 1.0 - 0.35 * u.strength * seam;
        } else if (u.surface >= 2 && scale.y >= 2.0) {
            float beam = 0.5 - 0.5 * cos(6.2831853 * fract(uv.y * u.native.y));
            if (u.surface == 2) {
                rgb *= 1.0 + u.strength * (0.40 * beam - 0.20);
            } else {
                float2 one = 1.0 / u.native;
                float3 halo = 0.25 * (frame.sample(blended, uv + float2(1.4, 0.7) * one).rgb + frame.sample(blended, uv + float2(-1.4, 0.7) * one).rgb
                                      + frame.sample(blended, uv + float2(1.4, -0.7) * one).rgb + frame.sample(blended, uv + float2(-1.4, -0.7) * one).rgb);
                float light = dot(rgb, float3(0.299, 0.587, 0.114));
                float width = mix(1.0, 0.45, light);
                rgb *= mix(1.0, mix(0.35, 1.18, pow(beam, width)), u.strength);
                float column = fract(in.position.x / 6.0) * 3.0;
                float3 mask = float3(column < 1.0, column >= 1.0 && column < 2.0, column >= 2.0);
                rgb *= mix(float3(1.0), 0.80 + 0.60 * mask, 0.6 * u.strength);
                rgb += 0.10 * u.strength * halo;
            }
        }
        return float4(clamp(rgb, 0.0, 1.0) * shown, 1.0);
    }
    """
}

@MainActor private final class NWRetroRefresh: NSObject {
    private weak var screen: NWRetroScreen?
    init(_ screen: NWRetroScreen) { self.screen = screen }
    @objc func tick(_ link: CADisplayLink) {
        guard let screen else { link.invalidate(); return }
        screen.refresh(link.targetTimestamp)
    }
}
#endif
