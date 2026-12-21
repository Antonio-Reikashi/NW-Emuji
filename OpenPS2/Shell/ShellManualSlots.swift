// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import UIKit
import ImageIO

enum ShellSlotMode: String { case save, load }

struct ShellSlotMetadata: Codable {
    var label: String?
    var savedAt: String?
    var gameTitle: String?
    var playTime: Int?
    var engine: String?
    var stateFormat: String?
    var bytes: Int64?

    static func stamp(_ console: ShellConsole) -> (String, String?) {
        if console == .ps2, ARMSX2Bridge.isEmujiBIOSActive() { return (ShellSaveFormat.Engine.ps2, ShellSaveFormat.StateFormat.ps2Emuji) }
        return ShellSaveFormat.stamp(console.isWii ? ShellConsole.wii.rawValue : console.rawValue)
    }

    static func thumbnail(_ url: URL) -> UIImage? { CGImageSourceCreateWithURL(url as CFURL, nil).flatMap(thumbnail) }
    static func thumbnail(data: Data) -> UIImage? { CGImageSourceCreateWithData(data as CFData, nil).flatMap(thumbnail) }
    private static func thumbnail(_ source: CGImageSource) -> UIImage? {
        guard let image = CGImageSourceCreateThumbnailAtIndex(source, 0, [kCGImageSourceCreateThumbnailFromImageAlways: true,
                  kCGImageSourceCreateThumbnailWithTransform: true, kCGImageSourceThumbnailMaxPixelSize: 320] as CFDictionary) else { return nil }
        return UIImage(cgImage: image)
    }

    static func url(_ state: URL) -> URL { state.appendingPathExtension("slot.json") }
    static func picture(_ state: URL) -> URL { state.appendingPathExtension("slot.jpg") }
    static func imageMIME(_ file: URL) -> String? {
        guard let handle = try? FileHandle(forReadingFrom: file) else { return nil }
        defer { try? handle.close() }
        guard let data = try? handle.read(upToCount: 12) else { return nil }
        if data.starts(with: [0xff, 0xd8, 0xff]) { return "image/jpeg" }
        if data.starts(with: [137,80,78,71,13,10,26,10]) { return "image/png" }
        if data.starts(with: Data("RIFF".utf8)), data.suffix(4) == Data("WEBP".utf8) { return "image/webp" }
        return nil
    }
    static func read(_ state: URL) -> Self {
        (try? Data(contentsOf: url(state))).flatMap { try? JSONDecoder().decode(Self.self, from: $0) } ?? Self()
    }
    func write(_ state: URL) throws { try JSONEncoder().encode(self).write(to: Self.url(state), options: .atomic) }
    static func name(_ text: String?) -> String? {
        guard let text else { return nil }
        let value = String(text.split(whereSeparator: { $0.isNewline }).joined(separator: " ").trimmingCharacters(in: .whitespacesAndNewlines).prefix(40))
        return value.isEmpty ? nil : value
    }
    static func timestamp(_ date: Date) -> String {
        let f = ISO8601DateFormatter()
        f.timeZone = .current
        return f.string(from: date)
    }
}

@MainActor struct ShellManualSlots {
    typealias Action = @MainActor (Int, @escaping @MainActor (Bool) -> Void) -> Void
    let files: ShellStateFiles
    let save: Action
    let load: Action
    var nativePreview: @Sendable (Int) -> Data? = { _ in nil }
    var check: @Sendable (Int) -> ShellStateLoad = { _ in .yes }
    var failure: @MainActor (Int) -> ShellStateNote? = { _ in .unreadable }
    var elsewhere: @Sendable () -> [ShellForeignSlot] = { [] }
    var companions: @Sendable (Int) -> [URL] = { _ in [] }
    var resumeTitle: String?
    var usualSize: Int64 = 64 << 20
    var checksRoom = false
    var patience = 15

    func file(_ number: Int) -> URL { files.url(number) }
    nonisolated func listing(_ system: String) -> ShellStateListing { .read(files, system: system, companions: companions, check: check) }

    nonisolated static func remove(_ state: URL, companions: [URL] = []) throws {
        let fm = FileManager.default
        if fm.fileExists(atPath: state.path) { try fm.removeItem(at: state) }
        for extra in [state.appendingPathExtension("backup"), ShellSlotMetadata.url(state), ShellSlotMetadata.picture(state)] + companions
        where fm.fileExists(atPath: extra.path) { try fm.removeItem(at: extra) }
    }

    static func preserveLegacyPS2Resume(_ files: ShellStateFiles) throws {
        let fm = FileManager.default
        let first = files.url(0), second = files.url(1)
        let marker = first.appendingPathExtension("layout-v2")
        guard !fm.fileExists(atPath: marker.path) else { return }
        try fm.createDirectory(at: marker.deletingLastPathComponent(), withIntermediateDirectories: true)
        if !fm.fileExists(atPath: first.path), fm.fileExists(atPath: second.path) {
            let temporary = marker.deletingLastPathComponent().appendingPathComponent(UUID().uuidString)
            defer { try? fm.removeItem(at: temporary) }
            try fm.copyItem(at: second, to: temporary)
            try fm.moveItem(at: temporary, to: first)
        }
        try Data().write(to: marker, options: .atomic)
    }
}

struct ShellForeignSlot: Identifiable, Sendable {
    let id: String
    let number: Int
    let label: String?
    let note: ShellStateNote

    static func beside(_ files: ShellStateFiles, start: String, note: (String) -> ShellStateNote) -> [Self] {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: files.folder.path)) ?? []
        return names.sorted().compactMap { name in
            guard name.hasPrefix(start), !name.hasPrefix(files.prefix), name.hasSuffix(files.suffix) else { return nil }
            let stem = name.dropLast(files.suffix.count)
            guard let number = Int(String(stem.reversed().prefix { $0.isNumber }.reversed())), ShellStateFiles.numbers.contains(number) else { return nil }
            let prefix = String(stem.reversed().drop { $0.isNumber }.reversed())
            guard prefix.count > start.count else { return nil }
            return Self(id: name, number: number, label: ShellSlotMetadata.read(files.folder.appendingPathComponent(name)).label, note: note(prefix))
        }
    }
}

struct ShellStateEntry: Identifiable, Sendable {
    let number: Int
    let url: URL
    let date: Date
    let bytes: Int64
    let metadata: ShellSlotMetadata
    let load: ShellStateLoad
    var id: Int { number }
    var version: String { "\(url.path)|\(date.timeIntervalSince1970)|\(bytes)" }
}

struct ShellStateListing: Sendable {
    var entries: [ShellStateEntry] = []
    var used: [Int] = []
    var writing = false
    var total: Int64 { entries.reduce(0) { $0 + $1.bytes } }
    var largest: Int64 { entries.map(\.bytes).max() ?? 0 }

    static func read(_ files: ShellStateFiles, system: String, companions: @Sendable (Int) -> [URL], check: @Sendable (Int) -> ShellStateLoad) -> Self {
        let keys: Set<URLResourceKey> = [.contentModificationDateKey, .fileSizeKey, .isRegularFileKey]
        func values(_ url: URL) -> URLResourceValues? {
            var url = url
            url.removeAllCachedResourceValues()
            return (try? url.resourceValues(forKeys: keys)).flatMap { $0.isRegularFile == true ? $0 : nil }
        }
        let found = files.scan(recordSuffix: ".slot.json")
        var listing = ShellStateListing(used: found.saved + found.pending, writing: !found.pending.isEmpty)
        for number in found.saved {
            let url = files.url(number)
            guard let state = values(url) else { continue }
            let metadata = ShellSlotMetadata.read(url)
            let written = state.contentModificationDate ?? .distantPast
            let recorded = values(ShellSlotMetadata.url(url))?.contentModificationDate
            if let recorded, written < recorded.addingTimeInterval(-3) { listing.writing = true }
            let short = ShellStateCheck.shortened(size: Int64(state.fileSize ?? 0), recorded: metadata.bytes, written: (written, recorded ?? .distantPast))
            let load = ShellStateCheck.stamp(system, engine: metadata.engine, format: metadata.stateFormat).map(ShellStateLoad.no) ?? (short ? .no(.damaged) : ShellStateCheck.remembered(url) ?? check(number))
            let beside = [url.appendingPathExtension("backup"), ShellSlotMetadata.url(url), ShellSlotMetadata.picture(url)] + companions(number)
            let bytes = beside.reduce(Int64(state.fileSize ?? 0)) { $0 + Int64(values($1)?.fileSize ?? 0) }
            listing.entries.append(ShellStateEntry(number: number, url: url, date: metadata.savedAt.flatMap { ISO8601DateFormatter().date(from: $0) } ?? written,
                                                   bytes: bytes, metadata: metadata, load: load))
        }
        listing.entries.sort { ($0.date, $0.number) > ($1.date, $1.number) }
        return listing
    }
}

@MainActor
enum ShellStatePictures {
    private static let cache: NSCache<NSString, UIImage> = {
        let cache = NSCache<NSString, UIImage>()
        cache.countLimit = 120
        return cache
    }()
    static func known(_ entry: ShellStateEntry) -> UIImage? { cache.object(forKey: entry.version as NSString) }
    static func load(_ entry: ShellStateEntry, native: @escaping @Sendable (Int) -> Data?) async -> UIImage? {
        if let known = known(entry) { return known }
        let picture = ShellSlotMetadata.picture(entry.url), number = entry.number
        let image = await Task.detached(priority: .userInitiated) { () -> UIImage? in
            guard !Task.isCancelled else { return nil }
            return ShellSlotMetadata.thumbnail(picture) ?? native(number).flatMap { ShellSlotMetadata.thumbnail(data: $0) }
        }.value
        if let image { cache.setObject(image, forKey: entry.version as NSString) }
        return image
    }
    static func clear() { cache.removeAllObjects() }
}

private struct ShellStatePicture: View {
    let entry: ShellStateEntry
    let native: @Sendable (Int) -> Data?
    @State private var image: UIImage?
    var body: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 6).fill(Color.secondary.opacity(0.13))
            if let image { Image(uiImage: image).resizable().scaledToFit() }
            else { Image(systemName: entry.number == 0 ? "arrow.counterclockwise" : "bookmark") }
        }
        .frame(width: 72, height: 54)
        .clipShape(RoundedRectangle(cornerRadius: 6))
        .accessibilityHidden(true)
        .task(id: entry.version) { image = await ShellStatePictures.load(entry, native: native) }
    }
}

struct ShellStateReason: View {
    let load: ShellStateLoad
    var body: some View {
        if let note = load.note {
            Label {
                Text(verbatim: note.text).fixedSize(horizontal: false, vertical: true)
            } icon: {
                Image(systemName: load.loadable ? "info.circle" : "nosign").foregroundStyle(load.loadable ? ShellPage.accent : ShellPage.warning)
            }
            .labelStyle(ShellStateReasonStyle())
            .font(.footnote)
            .foregroundStyle(ShellPage.text)
            .padding(.top, 2)
        }
    }
}

private struct ShellStateReasonStyle: LabelStyle {
    func makeBody(configuration: Configuration) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 5) { configuration.icon; configuration.title }
    }
}

struct ShellManualSlotSheet: View {
    let session: any ShellEmulatorSession
    let mode: ShellSlotMode
    var close: (() -> Void)?
    @Environment(\.dismiss) private var dismiss
    @State private var bank: ShellManualSlots?
    @State private var listing = ShellStateListing()
    @State private var foreign: [ShellForeignSlot] = []
    @State private var elsewhere: [ShellForeignSlot] = []
    @State private var ready = false
    @State private var busy = false
    @State private var attempt = 0
    @State private var reading = 0
    @State private var action: Action?
    @State private var name = ""
    @State private var message: String?
    @State private var settleChecks = 0
    private enum Action: Identifiable {
        case overwrite(Int), rename(Int), remove(Int)
        var id: String { String(describing: self) }
    }
    private static let large: Int64 = 2 << 30

    var body: some View {
        NavigationStack {
            ShellForm {
                if let bank {
                    Section {
                        if mode == .save { newRow }
                        else if shown.isEmpty { Text("Nessuno stato salvato.").foregroundStyle(.secondary) }
                        ForEach(shown) { entry in row(entry, bank) }
                    } header: { Text(verbatim: session.title + " · " + session.console.title) }
                    footer: {
                        VStack(alignment: .leading, spacing: 8) {
                            if listing.total > 0 { Text(verbatim: spaceNote).shellFootnote().accessibilityIdentifier("nw.slot.total") }
                            ShellFootnote(text: about).accessibilityIdentifier("nw.slot.about")
                        }
                    }
                    if !(foreign + elsewhere).isEmpty {
                        Section("Altri stati di questo gioco") {
                            ForEach(foreign + elsewhere) { item in
                                VStack(alignment: .leading, spacing: 4) {
                                    Text(verbatim: [L("Stato %ld", item.number), item.label].compactMap { $0 }.joined(separator: " · "))
                                        .font(.headline).foregroundStyle(ShellPage.secondary)
                                    ShellStateReason(load: .no(item.note))
                                }
                                .accessibilityElement(children: .combine)
                            }
                        }
                    }
                } else if ready {
                    Text("Stati non disponibili per questo gioco.")
                } else { ProgressView() }
            }
            .safeAreaInset(edge: .top, spacing: 0) { notice }
            .navigationTitle(mode == .save ? L("Salva stato") : L("Carica stato"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Chiudi") { leave() }.disabled(busy) }
                ToolbarItem(placement: .primaryAction) { if busy { ProgressView() } }
            }
            .onAppear { refresh(); ShellSaves.shared.incompatibleSlots { foreign = $0 } }
            .onDisappear { ShellStatePictures.clear() }
            .interactiveDismissDisabled(busy)
            .alert(actionTitle, isPresented: Binding(get: { action != nil }, set: { if !$0 { action = nil } }), presenting: action) { item in
                switch item {
                case .overwrite(let n):
                    Button("Sovrascrivi", role: .destructive) { write(n) }
                case .rename(let n):
                    TextField("Nome", text: $name)
                    Button("Salva") { rename(n) }
                case .remove(let n):
                    Button("Elimina", role: .destructive) { remove(n) }
                }
                Button("Annulla", role: .cancel) {}
            }
        }
    }

    @ViewBuilder private var notice: some View {
        if let message {
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Image(systemName: "exclamationmark.triangle").foregroundStyle(ShellPage.warning)
                Text(verbatim: message).font(.subheadline).foregroundStyle(ShellPage.text).fixedSize(horizontal: false, vertical: true)
                Spacer(minLength: 0)
            }
            .padding(12)
            .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(ShellPage.raised))
            .frame(maxWidth: 680)
            .padding(.horizontal, 16).padding(.vertical, 6)
            .frame(maxWidth: .infinity)
            .background(ShellPage.background)
            .accessibilityIdentifier("nw.slot.message")
        }
    }

    private var shown: [ShellStateEntry] { mode == .load ? listing.entries : listing.entries.filter { $0.number > 0 } }

    private var spaceNote: String {
        let size = ByteCountFormatter.string(fromByteCount: listing.total, countStyle: .file)
        return listing.total > Self.large ? L("Gli stati di questo gioco occupano %@. Qui puoi eliminare quelli che non ti servono più.", size)
                                          : L("Gli stati di questo gioco occupano %@.", size)
    }

    private var about: String {
        var text = [L("Uno stato si carica solo con lo stesso gioco e con una versione compatibile dell'app.")]
        if session.console == .ps2 { text.append(L("Su PlayStation 2 conta anche il BIOS con cui è stato salvato.")) }
        if session.console == .n3ds { text.append(L("Su Nintendo 3DS gli stati seguono il nome del file del gioco: se lo rinomini, non li trovi più finché non gli ridai quel nome.")) }
        text.append(L("Se uno stato non si può caricare, qui leggi perché e che cosa fare. Il salvataggio fatto dentro il gioco resta sempre il più sicuro."))
        return text.joined(separator: " ")
    }

    private func leave() { if let close { close() } else { dismiss() } }

    private func begin(failure: String) -> Int {
        attempt += 1
        busy = true
        let token = attempt
        Task { @MainActor in
            try? await Task.sleep(for: .seconds(bank?.patience ?? 15))
            guard busy, token == attempt else { return }
            attempt += 1
            busy = false
            message = failure
            refresh()
        }
        return token
    }

    private func title(_ number: Int) -> String { number == 0 ? (bank?.resumeTitle ?? L("Stato di ripresa")) : L("Stato %ld", number) }
    private var actionTitle: String {
        switch action {
        case .overwrite(let n): L("Sovrascrivere lo stato %ld?", n)
        case .rename(let n): L("Rinomina lo stato %ld", n)
        case .remove(let n): n == 0 ? L("Eliminare questo stato?") : L("Eliminare lo stato %ld?", n)
        case nil: ""
        }
    }

    private func refresh() {
        session.manualSlots { slots in
            bank = slots
            guard let slots else { ready = true; return }
            reading += 1
            let token = reading, system = session.console.rawValue
            let files = slots.files, companions = slots.companions, check = slots.check, others = slots.elsewhere
            Task { @MainActor in
                let (found, outside) = await Task.detached(priority: .userInitiated) {
                    (ShellStateListing.read(files, system: system, companions: companions, check: check), others())
                }.value
                guard token == reading else { return }
                listing = found
                elsewhere = outside
                ready = true
                settleIfWriting()
            }
        }
    }

    private func settleIfWriting() {
        guard listing.writing, settleChecks < 240 else { settleChecks = 0; return }
        settleChecks += 1
        let token = reading
        Task { @MainActor in
            try? await Task.sleep(for: .milliseconds(500))
            if token == reading { refresh() }
        }
    }

    private var newRow: some View {
        Button { if let n = ShellStateFiles.next(after: listing.used) { write(n) } } label: {
            HStack(spacing: 12) {
                ZStack {
                    RoundedRectangle(cornerRadius: 6).fill(ShellPage.accent.opacity(0.16))
                    Image(systemName: "plus").font(.system(size: 20, weight: .semibold)).foregroundStyle(ShellPage.accent)
                }.frame(width: 72, height: 54)
                Text("Nuovo stato").font(.headline)
                Spacer()
            }.contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .disabled(busy || !ready)
        .accessibilityIdentifier("nw.slot.new")
    }

    private func row(_ entry: ShellStateEntry, _ bank: ShellManualSlots) -> some View {
        let number = entry.number
        let played = entry.metadata.playTime.flatMap { $0 >= 60 ? Duration.seconds($0).formatted(.units(allowed: [.hours, .minutes], width: .narrow)) : nil }
        let details = [entry.date.formatted(date: .abbreviated, time: .shortened), played, ByteCountFormatter.string(fromByteCount: entry.bytes, countStyle: .file)]
        let dimmed = mode == .load && !entry.load.loadable
        return HStack {
            Button {
                if mode == .load { load(entry) } else { action = .overwrite(number) }
            } label: {
                HStack(spacing: 12) {
                    ShellStatePicture(entry: entry, native: bank.nativePreview).opacity(dimmed ? 0.4 : 1)
                    VStack(alignment: .leading, spacing: 2) {
                        Group {
                            Text(verbatim: [title(number), entry.metadata.label].compactMap { $0 }.joined(separator: " · ")).font(.headline)
                            Text(verbatim: details.compactMap { $0 }.joined(separator: " · ")).font(.caption).foregroundStyle(.secondary)
                        }.opacity(dimmed ? 0.5 : 1)
                        ShellStateReason(load: entry.load)
                    }
                    Spacer(minLength: 0)
                }.contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .disabled(busy)
            .allowsHitTesting(!dimmed)
            .accessibilityRemoveTraits(dimmed ? .isButton : [])
            .accessibilityIdentifier("nw.slot.\(number)")
            if number > 0 || bank.resumeTitle != nil {
                Menu {
                    if number > 0 { Button("Rinomina", systemImage: "pencil") { name = entry.metadata.label ?? ""; action = .rename(number) } }
                    Button("Elimina", systemImage: "trash", role: .destructive) { action = .remove(number) }
                } label: { Image(systemName: "ellipsis.circle").font(.system(size: 18)).frame(width: 40, height: 44).contentShape(Rectangle()) }
                .disabled(busy)
                .accessibilityLabel("Altre azioni")
                .accessibilityIdentifier("nw.slot.menu.\(number)")
            }
        }
    }

    private func write(_ n: Int) {
        guard !busy, let bank, ShellStateFiles.numbers.contains(n) else { return }
        var largest = listing.largest
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-states-no-room") { largest = 1 << 50 }
#endif
        if !bank.checksRoom, let needed = ShellStateRoom.missing(bank.files.folder, largest: largest, usual: bank.usualSize) {
            message = L("Lo spazio è quasi esaurito: per salvare uno stato servono almeno %@ liberi. Elimina gli stati che non ti servono o libera spazio sul dispositivo.",
                        ByteCountFormatter.string(fromByteCount: needed, countStyle: .file))
            return
        }
        message = nil
        let token = begin(failure: L("Salvataggio non riuscito."))
        let url = bank.file(n)
        let previousName = FileManager.default.fileExists(atPath: url.path) ? ShellSlotMetadata.read(url).label : nil
        ShellDiagnostics.noteStateSaving()
        bank.save(n) { ok in
            ShellDiagnostics.noteStateSave(ok)
            guard token == attempt else { return }
            guard ok else { busy = false; message = L("Salvataggio non riuscito."); return }
            session.snapshot { image in
                guard token == attempt else { return }
                do {
                    let stamp = ShellSlotMetadata.stamp(session.console)
                    let bytes = session.console == .vita ? nil : (try? FileManager.default.attributesOfItem(atPath: url.path))?[.size] as? Int64
                    try ShellSlotMetadata(label: previousName, savedAt: ShellSlotMetadata.timestamp(Date()), gameTitle: session.title,
                                          playTime: ShellPlayClock.shared.seconds(bank.files), engine: stamp.0, stateFormat: stamp.1, bytes: bytes).write(url)
                    let picture = ShellSlotMetadata.picture(url)
                    if let image, image.size.width > 0, image.size.height > 0 {
                        let width = min(320, image.size.width)
                        let size = CGSize(width: width, height: width * image.size.height / image.size.width)
                        let format = UIGraphicsImageRendererFormat(); format.scale = 1; format.opaque = true
                        let jpeg = UIGraphicsImageRenderer(size: size, format: format).jpegData(withCompressionQuality: 0.8) { _ in image.draw(in: CGRect(origin: .zero, size: size)) }
                        try jpeg.write(to: picture, options: .atomic)
                    } else if FileManager.default.fileExists(atPath: picture.path) { try FileManager.default.removeItem(at: picture) }
                    message = nil
                    ShellState.shared.notify(L("Stato %ld salvato.", n))
                } catch { message = error.localizedDescription }
                busy = false; refresh()
            }
        }
    }
    private func load(_ entry: ShellStateEntry) {
        guard !busy, let bank, entry.load.loadable else { return }
        message = nil
        let token = begin(failure: ShellStateNote.noAnswer.text)
        ShellDiagnostics.noteStateLoading()
        bank.load(entry.number) { ok in
            ShellDiagnostics.noteStateLoad(ok)
            guard token == attempt else { return }
            busy = false
            if ok { ShellPlayClock.shared.take(entry.metadata.playTime, bank.files) }
            if ok { leave(); session.pauseMenuVisible = false } else {
                let note = bank.failure(entry.number)
                ShellStateCheck.remember(entry.url, note)
                message = note?.text
                refresh()
            }
        }
    }
    private func remove(_ n: Int) {
        guard let bank, ShellStateFiles.numbers.contains(n) || (n == 0 && bank.resumeTitle != nil) else { return }
        do { try ShellManualSlots.remove(bank.file(n), companions: bank.companions(n)); message = nil } catch { message = error.localizedDescription }
        refresh()
    }
    private func rename(_ n: Int) {
        guard let bank, ShellStateFiles.numbers.contains(n) else { return }
        let url = bank.file(n)
        do {
            let recorded = (try? FileManager.default.attributesOfItem(atPath: ShellSlotMetadata.url(url).path))?[.modificationDate] ?? (try? FileManager.default.attributesOfItem(atPath: url.path))?[.modificationDate]
            var metadata = ShellSlotMetadata.read(url)
            metadata.label = ShellSlotMetadata.name(name)
            try metadata.write(url)
            if let recorded { try? FileManager.default.setAttributes([.modificationDate: recorded], ofItemAtPath: ShellSlotMetadata.url(url).path) }
            message = nil
        } catch { message = error.localizedDescription }
        refresh()
    }
}
