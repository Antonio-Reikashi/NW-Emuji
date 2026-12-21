// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation
import Metal
import QuartzCore
import UIKit

struct NWRetroLook: Codable, Equatable {
    enum Sharpness: Int, Codable, CaseIterable { case sharp, exact, smoothEdges }
    enum Surface: Int, Codable, CaseIterable { case plain, lcd, crt }
    var sharpness: Sharpness = .sharp
    var surface: Surface = .plain
    var screenColours = false
    var blendFrames = false
    var televisionShape = true

    static func handheld(_ system: GameSystem) -> Bool { [.gb, .gbc, .gba, .gg, .ws, .wsc, .nds].contains(system) }

    static func standard(_ system: GameSystem) -> NWRetroLook {
        var look = NWRetroLook()
        look.screenColours = handheld(system) && system != .gb
        look.blendFrames = [.gb, .gbc].contains(system)
        return look
    }

    private static func key(_ system: GameSystem) -> String { "nw.retro.look." + system.rawValue }
    private static func key(game: String) -> String { "nw.retro.look.game." + game }

    static func console(_ system: GameSystem) -> NWRetroLook {
        UserDefaults.standard.data(forKey: key(system)).flatMap { try? JSONDecoder().decode(NWRetroLook.self, from: $0) } ?? standard(system)
    }
    static func setConsole(_ look: NWRetroLook, _ system: GameSystem) {
        UserDefaults.standard.set(try? JSONEncoder().encode(look), forKey: key(system))
    }
    static func game(_ id: String) -> NWRetroLook? {
        UserDefaults.standard.data(forKey: key(game: id)).flatMap { try? JSONDecoder().decode(NWRetroLook.self, from: $0) }
    }
    static func setGame(_ look: NWRetroLook?, _ id: String) {
        UserDefaults.standard.set(look.flatMap { try? JSONEncoder().encode($0) }, forKey: key(game: id))
    }
    static func current(_ system: GameSystem, game id: String) -> NWRetroLook { game(id) ?? console(system) }
}

final class NWRetroScreen: UIView {
    var look = NWRetroLook()
    var system: GameSystem = .gb
    var image: UIImage? { didSet { draw(image) } }

    override class var layerClass: AnyClass { CAMetalLayer.self }
    private var metal: CAMetalLayer { layer as! CAMetalLayer }
    private static let device = MTLCreateSystemDefaultDevice()
    private static let pipeline: MTLRenderPipelineState? = {
        guard let device, let library = try? device.makeLibrary(source: shader, options: nil),
              let vertex = library.makeFunction(name: "nwRetroVertex"), let fragment = library.makeFunction(name: "nwRetroFragment") else { return nil }
        let description = MTLRenderPipelineDescriptor()
        description.vertexFunction = vertex
        description.fragmentFunction = fragment
        description.colorAttachments[0].pixelFormat = .bgra8Unorm
        return try? device.makeRenderPipelineState(descriptor: description)
    }()
    private lazy var queue = Self.device?.makeCommandQueue()
    private var current: MTLTexture?, previous: MTLTexture?
    private var uploaded: CGImage?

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

    func aspect(fallback: CGFloat) -> CGFloat {
        guard let image else { return fallback }
        if !NWRetroLook.handheld(system) && look.televisionShape { return 4.0 / 3.0 }
        return image.size.width / max(1, image.size.height)
    }

    private func texture(for image: CGImage) -> MTLTexture? {
        if image === uploaded, let current { return current }
        guard let device = Self.device, let data = image.dataProvider?.data, let bytes = CFDataGetBytePtr(data),
              image.bitsPerPixel == 32, CFDataGetLength(data) >= image.bytesPerRow * image.height else { return nil }
        var target = previous
        if target == nil || target!.width != image.width || target!.height != image.height {
            let description = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: image.width, height: image.height, mipmapped: false)
            description.usage = .shaderRead
            target = device.makeTexture(descriptor: description)
        }
        target?.replace(region: MTLRegionMake2D(0, 0, image.width, image.height), mipmapLevel: 0, withBytes: bytes, bytesPerRow: image.bytesPerRow)
        previous = current
        current = target
        if previous == nil || previous!.width != image.width || previous!.height != image.height { previous = target }
        uploaded = image
        return target
    }

    private func draw(_ image: UIImage?) {
        guard let cg = image?.cgImage, bounds.width > 0, let pipeline = Self.pipeline, let queue,
              let frame = texture(for: cg), let drawable = metal.nextDrawable(), let commands = queue.makeCommandBuffer() else { return }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = drawable.texture
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1)
        pass.colorAttachments[0].storeAction = .store
        guard let encoder = commands.makeRenderCommandEncoder(descriptor: pass) else { return }
        var uniforms = Uniforms(source: SIMD2(Float(frame.width), Float(frame.height)),
                                target: SIMD2(Float(drawable.texture.width), Float(drawable.texture.height)),
                                sharpness: Int32(look.sharpness.rawValue), surface: Int32(look.surface.rawValue),
                                colours: look.screenColours && NWRetroLook.handheld(system) ? colours(system) : 0,
                                blend: look.blendFrames && NWRetroLook.handheld(system) ? 0.5 : 0)
        encoder.setRenderPipelineState(pipeline)
        encoder.setFragmentTexture(frame, index: 0)
        encoder.setFragmentTexture(previous ?? frame, index: 1)
        encoder.setFragmentBytes(&uniforms, length: MemoryLayout<Uniforms>.stride, index: 0)
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        encoder.endEncoding()
        commands.present(drawable)
        commands.commit()
    }

    private func colours(_ system: GameSystem) -> Int32 { system == .nds ? 2 : 1 }

    private struct Uniforms {
        var source: SIMD2<Float>
        var target: SIMD2<Float>
        var sharpness: Int32
        var surface: Int32
        var colours: Int32
        var blend: Float
    }

    private static let shader = """
    #include <metal_stdlib>
    using namespace metal;

    struct Uniforms { float2 source; float2 target; int sharpness; int surface; int colours; float blend; };
    struct Varying { float4 position [[position]]; float2 uv; };

    vertex Varying nwRetroVertex(uint id [[vertex_id]]) {
        float2 corner = float2((id << 1) & 2, id & 2);
        Varying out;
        out.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
        out.uv = float2(corner.x, 1.0 - corner.y);
        return out;
    }

    static float4 pixelAt(texture2d<float> t, float2 p, float2 size) {
        constexpr sampler point(filter::nearest, address::clamp_to_edge);
        return t.sample(point, (clamp(p, float2(0.0), size - 1.0) + 0.5) / size);
    }

    static bool same(float4 a, float4 b) { return all(abs(a.rgb - b.rgb) < 0.004); }

    static float4 picture(texture2d<float> t, float2 uv, constant Uniforms& u) {
        constexpr sampler smooth(filter::linear, address::clamp_to_edge);
        float2 p = uv * u.source;
        float2 scale = u.target / u.source;
        if (u.sharpness == 1) {
            return pixelAt(t, floor(p), u.source);
        }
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
        return t.sample(smooth, (base + 0.5 + f) / u.source);
    }

    fragment float4 nwRetroFragment(Varying in [[stage_in]], texture2d<float> frame [[texture(0)]],
                                    texture2d<float> before [[texture(1)]], constant Uniforms& u [[buffer(0)]]) {
        float4 color = picture(frame, in.uv, u);
        if (u.blend > 0.0) { color = mix(color, picture(before, in.uv, u), u.blend); }
        float3 rgb = color.rgb;
        if (u.colours != 0) {
            float3 linear = pow(rgb, u.colours == 1 ? 2.3 : 2.2);
            bool reflective = u.colours == 1;
            float3 r = reflective ? float3(0.80, 0.12, 0.08) : float3(0.92, 0.05, 0.03);
            float3 g = reflective ? float3(0.15, 0.70, 0.15) : float3(0.06, 0.88, 0.06);
            float3 b = reflective ? float3(0.05, 0.20, 0.75) : float3(0.02, 0.07, 0.91);
            rgb = pow(clamp(float3(dot(r, linear), dot(g, linear), dot(b, linear)), 0.0, 1.0), 1.0 / 2.2);
        }
        float2 p = in.uv * u.source, q = fract(p);
        float2 scale = u.target / u.source;
        if (u.surface == 1 && min(scale.x, scale.y) >= 3.0) {
            float2 near = min(q, 1.0 - q) * scale;
            float gap = 1.0 - smoothstep(0.0, 1.0, min(near.x, near.y));
            rgb *= 1.0 - 0.12 * gap;
        } else if (u.surface == 2) {
            float lines = u.source.y > 300.0 ? u.source.y * 0.5 : u.source.y;
            if (u.target.y / lines >= 2.0) {
                float line = 0.5 - 0.5 * cos(6.2831853 * fract(in.uv.y * lines));
                rgb *= 0.88 + 0.24 * line;
            }
        }
        return float4(rgb, 1.0);
    }
    """
}
#endif
