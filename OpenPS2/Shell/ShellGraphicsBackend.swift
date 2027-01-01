// SPDX-License-Identifier: GPL-3.0-or-later
import QuartzCore
import SwiftUI

struct ShellBackendSettings: View {
    @AppStorage("nw.graphics.backend") private var preferred = 4
#if !NW_NOSWITCH
    @AppStorage("nw.graphics.switchDirect") private var direct = false
#endif

    private var explanation: String {
        var lines: [String] = []
#if !NW_NOSWITCH
        if ShellOptionalConsole.nx.isOn {
            lines.append(L("Per Switch, PS Vita e Nintendo 3DS. La scelta vale dalla prossima partita."))
            lines.append(NXL("L’invio diretto è sperimentale. Può ridurre le attese durante il disegno. Se noti difetti grafici, disattivalo e riavvia la partita."))
        } else {
            lines.append(L("Per PS Vita e Nintendo 3DS. La scelta vale dalla prossima partita."))
        }
#else
        lines.append(L("Per PS Vita e Nintendo 3DS. La scelta vale dalla prossima partita."))
#endif
        if #available(iOS 26.0, *) {
            if preferred == 4 { lines.append(L("Se Metal 4 non è disponibile, l’app prova Metal 3 e poi Vulkan.")) }
            if preferred == 3 { lines.append(L("Se Metal 3 non è disponibile, l’app usa Vulkan.")) }
#if !NW_NOSWITCH
            if ShellOptionalConsole.nx.isOn, preferred == 3 || preferred == 4 { lines.append(L("Se il driver Metal non è disponibile all’avvio, Switch usa Vulkan.")) }
#endif
        } else {
            lines.append(L("Metal 4 richiede iOS 26: con questa versione di iOS l’app usa Metal 3 o Vulkan."))
            if preferred == 3 || preferred == 4 { lines.append(L("Se Metal 3 non è disponibile, l’app usa Vulkan.")) }
#if !NW_NOSWITCH
            if ShellOptionalConsole.nx.isOn { lines.append(L("Con questa versione di iOS Switch usa Vulkan: il driver Metal richiede iOS 26.")) }
#endif
        }
        return lines.joined(separator: "\n")
    }

    private static var metal4: Bool {
        if #available(iOS 26.0, *) { return true }
        return false
    }

    private static func shown(_ value: Int) -> Int {
        if value == 4, !metal4 { return 3 }
        return [0, 3, 4].contains(value) ? value : 0
    }

    var body: some View {
        Section {
            ShellPicker(selection: Binding(get: { Self.shown(preferred) },
                                      set: { preferred = $0 })) {
                Text(verbatim: "Vulkan").tag(0)
                Text(verbatim: "Metal 3").tag(3)
                if Self.metal4 {
                    Text(verbatim: "Metal 4").tag(4)
                }
            } label: {
                Label("Motore grafico", systemImage: "display")
            }
            .accessibilityIdentifier("nw.settings.graphics-backend")
#if !NW_NOSWITCH
            if ShellOptionalConsole.nx.isOn {
                Toggle(isOn: $direct) {
                    ShellSwitchLabel(symbol: "arrow.right.to.line") { Text(verbatim: NXL("Invio diretto delle risorse Switch")) }
                }
                .accessibilityIdentifier("nw.settings.switch-direct")
            }
#endif
        } header: {
            Text("Grafica")
        } footer: {
            ShellFootnote(text: explanation)
        }
    }
}

struct ShellBackendReport: View {
    private let status = ShellBackendStatus.shared
    var body: some View {
        if status.sceneAPI != nil || status.compositionAPI != nil || status.lastRoute != nil {
            Section {
#if !NW_NOSWITCH
                if let api = status.sceneAPI {
                    ShellInfoRow("Ultimo disegno Switch", value: "Metal \(api)")
                        .accessibilityIdentifier("nw.settings.graphics-scene")
                }
                if let api = status.compositionAPI {
                    ShellInfoRow("Ultima composizione Switch", value: "Metal \(api)")
                }
#endif
                if let route = status.lastRoute {
                    ShellInfoRow("Ultimo passaggio grafico", value: route)
                        .accessibilityIdentifier("nw.settings.graphics-last")
                }
            } header: { Text("Grafica dell’ultima partita") }
        }
    }
}

@MainActor @Observable
final class ShellBackendStatus {
    static let shared = ShellBackendStatus()
    private var active = 0
    private var source = ""
    private var since = 0.0

    @ObservationIgnored private var lastSubmission: [String: Double] = [:]
    private(set) var compositionAPI: Int?
    private(set) var sceneAPI: Int?
    @ObservationIgnored private var stageSamples: [String: Double] = [:]
    private var queue = 0
    private var request = 0
    private var switchDriver: String?
    var switchChoice: (started: Double, useMetal: Bool) {
        (since, source == "nx" && (request == 3 || request == 4))
    }

    func confirmSwitchDriver(metal: Bool, started: Double) {
        guard source == "nx", started == since else { return }
        switchDriver = metal ? "Metal" : "Vulkan"
    }
    private var failures = 0
    private var lastIssue = 0
    private var issueVersion = 0
    private var issueCode = 0
    @ObservationIgnored private var updatedAt = 0.0

    func diagnosticFields(for console: ShellConsole) -> [String: Double] {
        guard source == console.rawValue, ["nx", "vita", "3ds"].contains(source) else { return [:] }
        var values = lastSubmission
        for (key, value) in stageSamples { values[key] = value }
        values["metal.request"] = Double(request)
        values["metal.pipeline"] = Double(active)
        values["metal.queue"] = Double(queue)
        values["metal.failures"] = Double(failures)
        values["metal.lastIssue"] = Double(lastIssue)
        values["metal.issueAPI"] = Double(issueVersion)
        values["metal.issueCode"] = Double(issueCode)
        if updatedAt > 0 { values["metal.ageMs"] = (ProcessInfo.processInfo.systemUptime - updatedAt) * 1000 }
        return values
    }

    var lastRoute: String? {
        guard updatedAt > 0 else { return nil }
        let console = source == "nx" ? "Switch" : source == "3ds" ? "3DS" : "PS Vita"
        let route = queue == 4 ? "MTL4" : "MTL"
        return active == 0 ? "\(console) · Vulkan" : "\(console) · Metal \(active) · \(route)"
    }

    private init() {
        NotificationCenter.default.addObserver(forName: .init("NWMetalStage"), object: nil,
                                               queue: .main) { [weak self] notification in
            guard let name = notification.userInfo?["source"] as? String,
                  let started = notification.userInfo?["started"] as? Double,
                  let kind = notification.userInfo?["kind"] as? String,
                  let api = notification.userInfo?["api"] as? Int,
                  let count = notification.userInfo?["completed"] as? NSNumber else { return }
            let completed = count.doubleValue
            MainActor.assumeIsolated {
                guard let self, self.source == name, started == self.since else { return }
                if kind == "scene", name == "nx", (api == 3 || api == 4), completed > 0 {
                    guard completed > (self.stageSamples["metal.sceneCompleted"] ?? 0) else { return }
                    self.sceneAPI = api
                    self.stageSamples["metal.sceneAPI"] = Double(api)
                    self.stageSamples["metal.sceneCompleted"] = completed
                } else if kind == "composition", name == "nx" {
                    self.compositionAPI = api
                    self.stageSamples["metal.compositionAPI"] = Double(api)
                    self.stageSamples["metal.compositionCompleted"] = completed
                }
            }
        }
        NotificationCenter.default.addObserver(forName: .init("NWMetalRouteIssue"), object: nil,
                                               queue: .main) { [weak self] notification in
            guard let name = notification.userInfo?["source"] as? String,
                  let started = notification.userInfo?["started"] as? Double,
                  let reason = notification.userInfo?["reason"] as? Int,
                  let version = notification.userInfo?["version"] as? Int,
                  let code = notification.userInfo?["code"] as? Int else { return }
            MainActor.assumeIsolated {
                guard let self, self.source == name, started >= self.since else { return }
                self.lastIssue = reason
                self.issueVersion = version
                self.issueCode = code
            }
        }
        NotificationCenter.default.addObserver(forName: .init("NWMetalPresentation"), object: nil,
                                               queue: .main) { [weak self] notification in
            guard let name = notification.userInfo?["source"] as? String,
                  let api = notification.userInfo?["api"] as? Int,
                  let started = notification.userInfo?["started"] as? Double else { return }
            let fields = ["queue", "pass", "spatial", "completed", "classic", "modern", "bridged", "slots", "reuse"]
            var values: [String: Double] = [:]
            for key in fields {
                if let value = notification.userInfo?[key] as? NSNumber { values["metal." + key] = value.doubleValue }
            }
            MainActor.assumeIsolated {
                guard let self, self.source == name, started >= self.since else { return }
                let kind = Int(values["metal.queue"] ?? 0)
                if self.active != api { self.active = api }
                if self.queue != kind { self.queue = kind }
                self.lastSubmission = values
                self.updatedAt = ProcessInfo.processInfo.systemUptime
                if api == 0 { self.failures += 1 }
            }
        }
    }

    func begin(_ console: ShellConsole) {
        since = ProcessInfo.processInfo.systemUptime
        source = console.rawValue
        switchDriver = nil
        active = 0
        compositionAPI = nil
        sceneAPI = nil
        stageSamples = [:]
        let saved = UserDefaults.standard.object(forKey: "nw.graphics.backend") as? Int ?? 4
        request = [0, 3, 4].contains(saved) ? saved : 0
        queue = 0
        failures = 0
        lastIssue = 0
        issueVersion = 0
        issueCode = 0
        lastSubmission = [:]
        updatedAt = 0
        UserDefaults.standard.removeVolatileDomain(forName: "NWMetalSession")
        UserDefaults.standard.setVolatileDomain(["api": request, "started": since, "source": source],
                                                forName: "NWMetalSession")
    }

    func title(_ console: ShellConsole) -> String? {
        if console.rawValue == "nx" { return source == "nx" ? switchDriver : nil }
        switch console.rawValue {
        case "nx", "vita", "3ds":
            if console.rawValue == source && (active == 3 || active == 4) {
                if active == 4 && queue == 3 { return "Vulkan · Metal 4 (MTL)" }
                return "Vulkan · Metal \(active)"
            }
            if console.rawValue == source, let api = sceneAPI ?? compositionAPI {
                return "Vulkan · Metal \(api)"
            }
            return "Vulkan"
        default:
            if console == .psp || console == .gc || console.isWii || console.microsoft || console == .wiiu { return "Metal" }
            if console == .ps2 { return Self.ps2Renderer }
            return nil
        }
    }

    private static var ps2Renderer: String? {
        let global = ARMSX2Bridge.getINIInt("EmuCore/GS", key: "Renderer", defaultValue: 17)
        let game = ARMSX2Bridge.currentGameISOName()
        let value = game == nil || game == "BIOS" ? global
            : ARMSX2Bridge.getPerGameINIInt("EmuCore/GS", key: "Renderer", defaultValue: global, forISO: game!)
        switch value {
        case -1, 17: return "Metal"
        case 13: return L("Software")
        default: return nil
        }
    }
}

struct ShellShaderWork: Equatable {
    var pending: Int?
    var stamp: UInt64?
}

@MainActor @Observable
final class ShellShaderActivity {
    static let shared = ShellShaderActivity()
    static let interval: TimeInterval = 0.25
    static let showAfter: CFTimeInterval = 0.2
    static let hold: CFTimeInterval = 1

    private(set) var line: String?
    private(set) var shownCount: Int?
    @ObservationIgnored private var timer: Timer?
    @ObservationIgnored private var following = false
    @ObservationIgnored private var session: ObjectIdentifier?
    @ObservationIgnored private var stamp: UInt64?
    @ObservationIgnored private var busySince: CFTimeInterval?
    @ObservationIgnored private var lastBusy: CFTimeInterval = 0
    @ObservationIgnored private var count: Int?
#if NW_TOOLS_DEV_IMPORT
    private static let mocked: Int? = {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-shader-line"), index + 1 < arguments.count else { return nil }
        return Int(arguments[index + 1])
    }()
#endif

    private init() {}

    func watch() {
        guard !following else { return }
        following = true
        follow()
    }

    private func follow() {
        let running = withObservationTracking {
            ShellSessionCenter.shared.current != nil
        } onChange: {
            DispatchQueue.main.async { MainActor.assumeIsolated { ShellShaderActivity.shared.follow() } }
        }
#if NW_TOOLS_DEV_IMPORT
        let playing = running || Self.mocked != nil
#else
        let playing = running
#endif
        if playing, timer == nil {
            let timer = Timer(timeInterval: Self.interval, repeats: true) { _ in
                MainActor.assumeIsolated { ShellShaderActivity.shared.tick() }
            }
            timer.tolerance = 0.05
            RunLoop.main.add(timer, forMode: .common)
            self.timer = timer
        } else if !playing {
            timer?.invalidate()
            timer = nil
            reset(nil)
        }
    }

    private func reset(_ id: ObjectIdentifier?) {
        session = id
        stamp = nil
        busySince = nil
        count = nil
        if line != nil { line = nil }
        if shownCount != nil { shownCount = nil }
    }

    private func tick() {
        let now = CACurrentMediaTime()
#if NW_TOOLS_DEV_IMPORT
        if let mocked = Self.mocked { update(busy: true, pending: mocked > 0 ? mocked : nil, now: now); return }
#endif
        guard let current = ShellSessionCenter.shared.current else { reset(nil); return }
        let id = ObjectIdentifier(current)
        if id != session { reset(id) }
        guard ShellPictureState.shown(current) else { busySince = nil; if line != nil { line = nil; shownCount = nil }; return }
        var busy = false
        var pending: Int?
        if let preparation = current.graphicsPreparation(), preparation.total > preparation.prepared {
            busy = true
            pending = preparation.total - preparation.prepared
        }
        if let work = current.shaderWork() {
            if let queued = work.pending, queued > 0 {
                busy = true
                pending = max(pending ?? 0, queued)
            }
            if let value = work.stamp {
                if let last = stamp, value > last || (value < last && value > 0) { busy = true }
                stamp = value
            }
        }
        update(busy: busy, pending: pending, now: now)
    }

    private func update(busy: Bool, pending: Int?, now: CFTimeInterval) {
        if busy {
            if busySince == nil || now - lastBusy > Self.hold { busySince = now }
            lastBusy = now
            count = pending
        } else if now - lastBusy > Self.hold {
            busySince = nil
        }
        var text: String?
        var number: Int?
        if let since = busySince, line != nil || lastBusy - since >= Self.showAfter {
            if !busy, let line { text = line; number = shownCount }
            else if let count, count > 0 { text = L("Preparazione shader: %lld", Int64(count)); number = count }
            else { text = L("Preparazione shader…") }
        }
        if number != shownCount { shownCount = number }
        if text != line { line = text }
    }
}

struct ShellShaderLine: View {
    var compact = false
    var stacked = false
    var body: some View {
        let activity = ShellShaderActivity.shared
        if let line = activity.line {
            Group {
                if stacked {
                    VStack(spacing: 1) {
                        Image(systemName: "gearshape.2")
                        Text(verbatim: activity.shownCount.map { L("Shader %lld", Int64($0)) } ?? L("Shader…"))
                    }
                } else {
                    Label { Text(verbatim: line) } icon: { Image(systemName: "gearshape.2") }
                        .labelStyle(.titleAndIcon)
                }
            }
            .font(.system(size: compact ? 10 : 11, weight: .semibold).monospacedDigit())
            .foregroundStyle(ShellTheme.mint)
            .lineLimit(1).minimumScaleFactor(0.6)
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(Text(verbatim: line))
            .accessibilityIdentifier("nw.game.shader-line")
            .transition(.opacity)
        }
    }
}

enum ShellEngineSymbol {
    private static let lock = NSLock()
    nonisolated(unsafe) private static var found: [String: UnsafeMutableRawPointer] = [:]

    static func find(_ name: String, in framework: String) -> UnsafeMutableRawPointer? {
        lock.lock(); defer { lock.unlock() }
        if let symbol = found[name] { return symbol }
        var symbol = dlsym(UnsafeMutableRawPointer(bitPattern: -2), name)
        if symbol == nil, let handle = dlopen("@rpath/\(framework).framework/\(framework)", RTLD_NOW | RTLD_NOLOAD) {
            symbol = dlsym(handle, name)
            dlclose(handle)
        }
        if let symbol { found[name] = symbol }
        return symbol
    }
}

struct ShellBackendLabel: View {
    let console: ShellConsole
    var body: some View {
        if let title = ShellBackendStatus.shared.title(console) {
            Text(verbatim: title)
                .font(.system(size: 11, weight: .semibold))
                .foregroundStyle(ShellTheme.mint)
                .lineLimit(1).minimumScaleFactor(0.75)
                .accessibilityIdentifier("nw.game.graphics-backend")
        }
    }
}
