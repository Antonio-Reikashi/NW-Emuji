// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics
import CryptoKit
import Foundation
import ImageIO
import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

struct ShellCoverFiles: Sendable {
    static let saveName = "cover.jpg"
    static let standard = ShellCoverFiles(folder: NWStorage.applicationSupport.appendingPathComponent("NWLibrary/Covers", isDirectory: true))
    let folder: URL
    private static let lock = NSLock()

    private var index: URL { folder.appendingPathComponent("index.json") }
    func all() -> [String: String] {
        (try? Data(contentsOf: index)).flatMap { try? JSONDecoder().decode([String: String].self, from: $0) } ?? [:]
    }
    func url(_ game: String) -> URL? {
        all()[game].map { folder.appendingPathComponent($0) }.flatMap { FileManager.default.fileExists(atPath: $0.path) ? $0 : nil }
    }
    private func change(_ body: (inout [String: String]) throws -> Void) throws {
        Self.lock.lock(); defer { Self.lock.unlock() }
        var covers = all()
        try body(&covers)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        try JSONEncoder().encode(covers).write(to: index, options: .atomic)
    }
    func set(_ jpeg: Data, for game: String) throws {
        try change { covers in
            let name = SHA256.hash(data: Data(game.utf8)).prefix(8).map { String(format: "%02x", $0) }.joined() + "-" + UUID().uuidString.prefix(8) + ".jpg"
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try jpeg.write(to: folder.appendingPathComponent(name), options: .atomic)
            if let old = covers[game] { try? FileManager.default.removeItem(at: folder.appendingPathComponent(old)) }
            covers[game] = name
        }
    }
    func remove(_ game: String) {
        guard all()[game] != nil else { return }
        try? change { covers in
            if let old = covers.removeValue(forKey: game) { try? FileManager.default.removeItem(at: folder.appendingPathComponent(old)) }
        }
    }
    func rename(_ old: String, to new: String) {
        guard old != new, all()[old] != nil else { return }
        try? change { covers in
            if let replaced = covers[new] { try? FileManager.default.removeItem(at: folder.appendingPathComponent(replaced)) }
            covers[new] = covers.removeValue(forKey: old)
        }
    }

    static func prepared(_ data: Data) -> Data? {
        guard let source = CGImageSourceCreateWithData(data as CFData, [kCGImageSourceShouldCache: false] as CFDictionary),
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, [kCGImageSourceCreateThumbnailFromImageAlways: true,
                  kCGImageSourceCreateThumbnailWithTransform: true, kCGImageSourceThumbnailMaxPixelSize: 1024] as CFDictionary),
              image.width >= 16, image.height >= 16, let space = CGColorSpace(name: CGColorSpace.sRGB),
              let context = CGContext(data: nil, width: image.width, height: image.height, bitsPerComponent: 8, bytesPerRow: 0, space: space,
                                      bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return nil }
        let frame = CGRect(x: 0, y: 0, width: image.width, height: image.height)
        context.setFillColor(CGColor(srgbRed: 0.055, green: 0.04, blue: 0.11, alpha: 1))
        context.fill(frame)
        context.interpolationQuality = .high
        context.draw(image, in: frame)
        let out = NSMutableData()
        guard let drawn = context.makeImage(), let target = CGImageDestinationCreateWithData(out, UTType.jpeg.identifier as CFString, 1, nil) else { return nil }
        CGImageDestinationAddImage(target, drawn, [kCGImageDestinationLossyCompressionQuality: 0.86] as CFDictionary)
        return CGImageDestinationFinalize(target) ? out as Data : nil
    }
}

@MainActor @Observable
final class ShellCovers {
    static let shared = ShellCovers()
    private(set) var revision = 0
    @ObservationIgnored private var covers: [String: String]
    @ObservationIgnored private let files = ShellCoverFiles.standard

    private init() { covers = files.all() }

    func url(_ game: String) -> URL? { covers[game].map { files.folder.appendingPathComponent($0) } }
    func reload() { covers = files.all(); revision += 1 }

    func set(_ data: Data, for game: String) async -> Bool {
        let files = files
        let done = await Task.detached(priority: .userInitiated) { () -> Bool in
            guard let jpeg = ShellCoverFiles.prepared(data) else { return false }
            return (try? files.set(jpeg, for: game)) != nil
        }.value
        if done { reload() }
        return done
    }
    func remove(_ game: String) { guard covers[game] != nil else { return }; files.remove(game); reload() }
    func rename(_ old: String, to new: String) { guard covers[old] != nil else { return }; files.rename(old, to: new); reload() }
}

extension ShellLoungeItem {
    func covered(_ url: URL?) -> ShellLoungeItem {
        guard let url else { return self }
        var item = ShellLoungeItem(id: id, title: title, console: console, source: source, art: url, background: background, artIsIcon: false,
                                   artIsPhoto: false, favorite: favorite, played: played, recentRank: recentRank, file: file)
        item.artIsCover = true
        return item
    }
}

struct ShellCoverPicture: View {
    let image: UIImage
    private static let visible: CGFloat = 0.86

    var body: some View {
        GeometryReader { geo in
            let a = image.size.width / max(1, image.size.height), b = geo.size.width / max(1, geo.size.height)
            ZStack {
                if min(a, b) / max(a, b) >= Self.visible {
                    Image(uiImage: image).resizable().scaledToFill()
                } else {
                    Image(uiImage: image).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height)
                        .blur(radius: geo.size.width * 0.08).overlay(Color.black.opacity(0.35))
                    Image(uiImage: image).resizable().scaledToFit()
                }
            }
            .frame(width: geo.size.width, height: geo.size.height)
            .clipped()
        }
    }
}

struct ShellCoverSheet: View {
    let item: ShellLoungeItem
    @State private var covers = ShellCovers.shared
    @State private var photo: PhotosPickerItem?
    @State private var choosingFile = false
    @State private var working = false
    @State private var dropping = false
    @State private var message: String?

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    preview.frame(maxWidth: .infinity).listRowInsets(EdgeInsets(top: 18, leading: 16, bottom: 18, trailing: 16))
                }
                Section {
                    PhotosPicker(selection: $photo, matching: .images) { Label("Scegli da Foto", systemImage: "photo") }
                        .accessibilityIdentifier("nw.cover.photos")
                    Button { choosingFile = true } label: { Label("Scegli da File", systemImage: "folder") }
                        .accessibilityIdentifier("nw.cover.files")
                    if covers.url(item.id) != nil {
                        Button(role: .destructive) { covers.remove(item.id); message = nil } label: { Label("Ripristina copertina originale", systemImage: "arrow.uturn.backward") }
                            .accessibilityIdentifier("nw.cover.restore")
                    }
                } footer: {
                    VStack(alignment: .leading, spacing: 6) {
                        if let message { Text(verbatim: message).foregroundStyle(ShellPage.warning) }
                        ShellFootnote("La copertina resta su questo dispositivo ed entra nell'esportazione dei salvataggi. Puoi anche trascinare un'immagine sul riquadro qui sopra.")
                    }
                }
                .disabled(working)
            }
            .navigationTitle(Text("Cambia copertina"))
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
            .fileImporter(isPresented: $choosingFile, allowedContentTypes: [.image]) { result in
                guard case .success(let url) = result else { return }
                use { await Self.contents(of: url) }
            }
            .onChange(of: photo) { _, chosen in
                guard let chosen else { return }
                photo = nil
                use { try? await chosen.loadTransferable(type: Data.self) }
            }
        }
    }

    private var preview: some View {
        VStack(spacing: 10) {
            ZStack {
                ShellStandardArt(item: item.covered(covers.url(item.id)), pixels: 480).id(covers.url(item.id))
                if working { ProgressView().controlSize(.large).padding(14).background(.black.opacity(0.45), in: RoundedRectangle(cornerRadius: 12)) }
            }
            .frame(width: 150, height: 200)
            .overlay(RoundedRectangle(cornerRadius: 10, style: .continuous).strokeBorder(ShellPage.accent, lineWidth: dropping ? 3 : 0))
            .onDrop(of: [.image], isTargeted: $dropping) { providers in
                guard !working, let provider = providers.first else { return false }
                working = true
                message = nil
                Self.load(provider) { data in Task { @MainActor in await finish(data) } }
                return true
            }
            Text(verbatim: item.title).font(.headline).multilineTextAlignment(.center)
        }
    }

    private func use(_ read: @escaping @MainActor () async -> Data?) {
        guard !working else { return }
        working = true
        message = nil
        Task { @MainActor in await finish(await read()) }
    }
    private func finish(_ data: Data?) async {
        let done = if let data { await covers.set(data, for: item.id) } else { false }
        working = false
        if !done { message = L("Questa immagine non si può usare.") }
    }

    nonisolated private static func contents(of url: URL) async -> Data? {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        return try? Data(contentsOf: url)
    }
    nonisolated private static func load(_ provider: NSItemProvider, _ done: @escaping @MainActor @Sendable (Data?) -> Void) {
        _ = provider.loadDataRepresentation(forTypeIdentifier: UTType.image.identifier) { data, _ in
            DispatchQueue.main.async { MainActor.assumeIsolated { done(data) } }
        }
    }
}
