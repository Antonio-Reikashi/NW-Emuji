// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit
import WebKit
import AuthenticationServices

@MainActor @Observable
final class ShellStudyAccount {
    static let shared = ShellStudyAccount()
    enum Status: Equatable { case unknown, signedOut, signedIn }
    var status: Status = .unknown
    var name: String?
    var plan: String?
    var premium = false
    fileprivate func update(_ body: [String: Any]) {
        let signedIn = body["signedIn"] as? Bool ?? false
        status = signedIn ? .signedIn : .signedOut
        name = signedIn ? (body["name"] as? String).flatMap { $0.isEmpty ? nil : String($0.prefix(60)) } : nil
        plan = signedIn ? (body["plan"] as? String).map { String($0.prefix(40)) } : nil
        premium = signedIn && (body["premium"] as? Bool ?? false)
    }
}

@MainActor
enum ShellStudy {
    static let production = URL(string: "https://www.nihongowayfinder.com")!
    static let page: URL = {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-study-page"), index + 1 < arguments.count,
           let url = URL(string: arguments[index + 1]), url.scheme == "http", ["localhost", "127.0.0.1"].contains(url.host ?? "") { return url }
#endif
        return production.appendingPathComponent("play-study")
    }()
    static var origin: URL { URL(string: "\(page.scheme!)://\(page.host!)\(page.port.map { ":\($0)" } ?? "")")! }
    static var isProduction: Bool { page.host == production.host }
    static let maximumText = 2000

    static func prewarm() { ShellStudyWeb.shared.prewarm() }

    static func signOut() { ShellStudyWeb.shared.requestSignOut() }

#if NW_TOOLS_DEV_IMPORT
    static func devSignIn(provider: String) { ShellStudyWeb.shared.signInWithSafari(provider: provider) }
#endif

    static func openAccount(from host: UIViewController) {
        host.present(ShellStudyPanel(image: nil, blocks: [], filter: .unfiltered, onClose: {}, account: true), animated: true)
    }

    static func open(from host: UIViewController, resume: @escaping () -> Void) {
        let serial = ARMSX2Bridge.currentDiscIdentity().lowercased().replacingOccurrences(of: "-", with: "")
        let disc = serial.range(of: #"^[a-z]{4}[0-9]{5}$"#, options: .regularExpression) == nil ? nil : serial
        NWPS2Capture { image, error, resumeCapture in
            MainActor.assumeIsolated {
                guard let image else {
                    resumeCapture?(); resume()
                    let alert = UIAlertController(title: L("Studio"), message: error, preferredStyle: .alert)
                    alert.addAction(UIAlertAction(title: "OK", style: .default))
                    host.present(alert, animated: true)
                    return
                }
                open(image: image, from: host, ps2Disc: disc, resume: { resumeCapture?(); resume() })
            }
        }
    }

    static func open(image: UIImage, from host: UIViewController, ps2Disc: String? = nil, resume: @escaping () -> Void) {
        let job = StudyJob(image: image, finish: resume)
        let wantsPicture = ShellStudyWeb.shared.pictures
        DispatchQueue.global(qos: .userInitiated).async {
            let recognized = StudyLines((try? NWOpenOCR.recognize(job.image)) ?? [])
            let picture = wantsPicture ? ShellStudyPicture.encode(job.image) : nil
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    let blocks = studyBlocks(recognized.lines)
                    let filter = NWStudyTextFilter.current
                    let shown = filter == .unfiltered ? blocks : blocks.filter { filter.containsTarget($0.text) }
                    let scan = ShellStudyScan.record(shown, image: job.image)
                    let capture = scan.flatMap { ShellSaves.shared.recordScan($0.record, frame: $0.frame) }
                    host.present(ShellStudyPanel(image: job.image, picture: picture, blocks: blocks, filter: filter, onClose: job.finish, scan: capture, ps2Disc: ps2Disc), animated: true)
                }
            }
        }
    }

    static func groupRows<Item>(_ rows: [(item: Item, text: String, box: CGRect)]) -> [(items: [Item], area: CGRect)] {
        let sorted = rows.filter { !$0.text.trimmingCharacters(in: .whitespaces).isEmpty }
            .sorted { abs($0.box.midY - $1.box.midY) < min($0.box.height, $1.box.height) * 0.5 ? $0.box.minX < $1.box.minX : $0.box.minY < $1.box.minY }
        var blocks: [(items: [Item], area: CGRect, last: CGRect)] = []
        for row in sorted {
            let height = max(row.box.height, 0.001)
            if let index = blocks.lastIndex(where: { block in
                let gap = row.box.minY - block.last.maxY
                let overlap = min(row.box.maxX, block.area.maxX) - max(row.box.minX, block.area.minX)
                let leftAligned = abs(row.box.minX - block.area.minX) < height * 1.5
                return gap > -height * 0.5 && gap < height * 0.9 && (overlap > 0 || leftAligned)
            }) {
                blocks[index].items.append(row.item)
                blocks[index].area = blocks[index].area.union(row.box)
                blocks[index].last = row.box
            } else {
                blocks.append((items: [row.item], area: row.box, last: row.box))
            }
        }
        return blocks.map { (items: $0.items, area: $0.area) }
    }

    static func textBlocks(_ rows: [(text: String, box: CGRect)]) -> [[String]] {
        groupRows(rows.map { (item: $0.text, text: $0.text, box: $0.box) }).map(\.items)
    }

    static func studyBlocks(_ lines: [NWOpenOCRLine]) -> [ShellStudyBlock] {
        groupRows(lines.map { (item: $0, text: $0.string, box: $0.bounds) }).map { ShellStudyBlock(lines: $0.items, area: $0.area) }
    }

    static func pictureBlock(text: String, area: CGRect) -> ShellStudyBlock {
        let rows = text.components(separatedBy: "\n").filter { !$0.trimmingCharacters(in: .whitespaces).isEmpty }
        let vertical = area.height > area.width * 1.5
        let count = CGFloat(max(rows.count, 1))
        let lines = rows.enumerated().map { index, row -> NWOpenOCRLine in
            let step = CGFloat(index)
            let box = vertical ? CGRect(x: area.maxX - area.width * (step + 1) / count, y: area.minY, width: area.width / count, height: area.height)
                               : CGRect(x: area.minX, y: area.minY + area.height * step / count, width: area.width, height: area.height / count)
            return NWOpenOCRLine(NWOCRLine(text: row, bounds: box, recognized: nil))
        }
        return ShellStudyBlock(lines: lines, area: area)
    }

#if NW_TOOLS_DEV_IMPORT
    static func devTap(_ point: CGPoint) { ShellStudyWeb.shared.panel?.devTap(point) }
    static func devClose() { ShellStudyWeb.shared.panel?.finish() }
    static func devReload() { ShellStudyWeb.shared.web?.evaluateJavaScript("location.reload()") }
#endif
}

enum ShellStudyPicture {
    static let longSide: CGFloat = 1280
    static let maximumLength = 3_000_000

    nonisolated static func encode(_ image: UIImage) -> String? {
        let pixels = CGSize(width: image.size.width * image.scale, height: image.size.height * image.scale)
        guard pixels.width >= 1, pixels.height >= 1 else { return nil }
        let factor = min(1, longSide / max(pixels.width, pixels.height))
        let size = CGSize(width: max(1, (pixels.width * factor).rounded()), height: max(1, (pixels.height * factor).rounded()))
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        let frame = UIGraphicsImageRenderer(size: size, format: format).image { _ in image.draw(in: CGRect(origin: .zero, size: size)) }
        for quality: CGFloat in [0.8, 0.6, 0.45] {
            guard let data = frame.jpegData(compressionQuality: quality) else { return nil }
            let url = "data:image/jpeg;base64," + data.base64EncodedString()
            if url.utf8.count <= maximumLength { return url }
        }
        return nil
    }
}

enum ShellStudyPictureBlocks {
    static let maximumBlocks = 200
    static let maximumText = 2000

    static func parse(_ entries: [Any]) -> [(text: String, area: CGRect)] {
        var result: [(text: String, area: CGRect)] = []
        for entry in entries {
            guard result.count < maximumBlocks else { break }
            guard let block = entry as? [String: Any], let x = number(block["x"]), let y = number(block["y"]),
                  let w = number(block["w"]), let h = number(block["h"]), let raw = block["text"] as? String else { continue }
            let text = String(raw.replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n").prefix(maximumText))
            guard !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { continue }
            let left = clamp(x), top = clamp(y)
            let width = min(clamp(w), 1 - left), height = min(clamp(h), 1 - top)
            guard width > 0, height > 0 else { continue }
            result.append((text, CGRect(x: left, y: top, width: width, height: height)))
        }
        return result
    }

    private static func number(_ value: Any?) -> Double? {
        guard let value = value as? NSNumber, CFGetTypeID(value) != CFBooleanGetTypeID(), value.doubleValue.isFinite else { return nil }
        return value.doubleValue
    }

    private static func clamp(_ value: Double) -> Double { min(1, max(0, value)) }
}

struct ShellStudyBlock {
    let lines: [NWOpenOCRLine]
    let area: CGRect
    var text: String { lines.map(\.string).joined(separator: "\n") }

    var sentences: [NSRange] { Self.sentenceRanges(text) }

    static func sentenceRanges(_ text: String) -> [NSRange] {
        let string = text as NSString
        let terminators = CharacterSet(charactersIn: "。！？!?")
        let closers = CharacterSet(charactersIn: "」』）)】〕”’\"')")
        var result: [NSRange] = []
        var start = 0, index = 0
        func flush(_ end: Int) {
            let range = NSRange(location: start, length: end - start)
            if range.length > 0, !string.substring(with: range).trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { result.append(range) }
            start = end
        }
        while index < string.length {
            let range = string.rangeOfComposedCharacterSequence(at: index)
            let character = string.substring(with: range)
            index = NSMaxRange(range)
            if character.unicodeScalars.allSatisfy({ terminators.contains($0) }) {
                while index < string.length {
                    let next = string.rangeOfComposedCharacterSequence(at: index)
                    let following = string.substring(with: next)
                    guard following.unicodeScalars.allSatisfy({ closers.contains($0) || terminators.contains($0) }) else { break }
                    index = NSMaxRange(next)
                }
                flush(index)
            }
        }
        flush(string.length)
        return result.isEmpty ? [NSRange(location: 0, length: string.length)] : result
    }

    func confidence(for range: NSRange) -> Double? {
        var location = 0, lowest: Float?
        for line in lines {
            let length = (line.string as NSString).length
            let row = NSRange(location: location, length: length)
            if NSIntersectionRange(row, range).length > 0 || (length == 0 && NSLocationInRange(location, range)) {
                lowest = min(lowest ?? 1, line.confidence)
            }
            location += length + 1
        }
        return lowest.map { Double(min(1, max(0, $0))) }
    }

    func candidates(forSentence index: Int) -> [String] {
        let own = sentences
        let rows = lines.map { line in
            var options: [String] = []
            for value in line.consensusAlternatives + line.alternatives where value != line.string && !options.contains(value) { options.append(value) }
            return (line.string, options)
        }
        let depth = min(4, rows.map { $0.1.count }.max() ?? 0)
        guard depth > 0 else { return [] }
        var result: [String] = []
        let current = (text as NSString).substring(with: own[min(index, own.count - 1)])
        func add(_ variant: String) {
            let parts = ShellStudyBlock.sentenceRanges(variant)
            let piece: String
            if parts.count == own.count, index < parts.count { piece = (variant as NSString).substring(with: parts[index]) }
            else if own.count == 1 { piece = variant }
            else { return }
            let trimmed = piece.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmed.isEmpty, trimmed != current.trimmingCharacters(in: .whitespacesAndNewlines), !result.contains(trimmed) { result.append(trimmed) }
        }
        for (r, row) in rows.enumerated() {
            for option in row.1.prefix(3) {
                add(rows.enumerated().map { $0.offset == r ? option : $0.element.0 }.joined(separator: "\n"))
                if result.count >= 8 { return result }
            }
        }
        for k in 0..<depth {
            add(rows.map { k < $0.1.count ? $0.1[k] : $0.0 }.joined(separator: "\n"))
            if result.count >= 8 { break }
        }
        return Array(result.prefix(8))
    }

    func rectangles(for range: NSRange) -> [CGRect] {
        var rects: [CGRect] = []
        var offset = 0
        for line in lines {
            let length = (line.string as NSString).length
            let row = NSRange(location: offset, length: length)
            if let overlap = row.intersection(range), overlap.length > 0 {
                let local = NSRange(location: overlap.location - offset, length: overlap.length)
                let value = line.rectangles(for: [NSValue(range: local)], text: line.string).first as? NSValue
                rects.append(value?.cgRectValue ?? line.bounds)
            }
            offset += length + 1
        }
        return rects
    }

    func focus(at point: CGPoint) -> Int? {
        var offset = 0
        var best: (distance: CGFloat, offset: Int)?
        for line in lines {
            let string = line.string as NSString
            let tolerance = max(line.bounds.height, 0.01) * 0.6
            if line.bounds.insetBy(dx: -tolerance, dy: -tolerance).contains(point) {
                var ranges: [NSRange] = []
                var location = 0
                while location < string.length {
                    let range = string.rangeOfComposedCharacterSequence(at: location)
                    ranges.append(range); location = NSMaxRange(range)
                }
                let rects = line.rectangles(for: ranges.map { NSValue(range: $0) }, text: line.string)
                for (range, value) in zip(ranges, rects) {
                    guard let rect = (value as? NSValue)?.cgRectValue else { continue }
                    let distance = hypot(rect.midX - point.x, rect.midY - point.y)
                    if best == nil || distance < best!.distance { best = (distance, offset + range.location) }
                }
                if best == nil, string.length > 0 {
                    let vertical = line.bounds.height > line.bounds.width * 1.5
                    let fraction = vertical ? (point.y - line.bounds.minY) / max(line.bounds.height, 0.001)
                                            : (point.x - line.bounds.minX) / max(line.bounds.width, 0.001)
                    best = (0, offset + min(string.length - 1, max(0, Int(fraction * CGFloat(string.length)))))
                }
            }
            offset += string.length + 1
        }
        return best?.offset
    }
}

@MainActor
private final class ShellStudyWeb: NSObject, WKNavigationDelegate, WKScriptMessageHandler {
    static let shared = ShellStudyWeb()
    private(set) var web: WKWebView?
    private var ready = false
    private var pending: (text: String, id: String?, focus: Int?, confidence: Double?, candidates: [String], ps2Disc: String?)?
    private var current: (text: String, id: String?, focus: Int?, confidence: Double?, candidates: [String], ps2Disc: String?)?
    private var replay = false
    private(set) var pagePictureID: String?
    private var loaded = false
    private(set) var pictures = false
    weak var panel: ShellStudyPanel?

    func prewarm() {
        guard !loaded else { return }
        loaded = true
        ready = false
        let view = web ?? makeWebView()
        var parts = URLComponents(url: ShellStudy.page, resolvingAgainstBaseURL: false)!
        let palette = ShellTheme.webPalette.sorted { $0.key < $1.key }.map { "\($0.key):\($0.value)" }.joined(separator: ",")
        parts.percentEncodedFragment = "scheme=\(ShellTheme.isLight ? "light" : "dark")&palette=" + palette
        view.load(URLRequest(url: parts.url!))
    }

    private func makeWebView() -> WKWebView {
        let configuration = WKWebViewConfiguration()
        configuration.limitsNavigationsToAppBoundDomains = ShellStudy.isProduction
        configuration.userContentController.add(WeakMessageHandler(self), name: "nwPlayStudy")
        let view = WKWebView(frame: CGRect(x: 0, y: 0, width: 400, height: 500), configuration: configuration)
        view.navigationDelegate = self
        view.isOpaque = false
        view.backgroundColor = .clear
        view.scrollView.contentInsetAdjustmentBehavior = .never
        web = view
        return view
    }

    func send(_ text: String, id: String? = nil, focus: Int? = nil, confidence: Double? = nil, candidates: [String] = [], ps2Disc: String? = nil) {
        let text = String(text.prefix(ShellStudy.maximumText))
        guard !text.isEmpty else { return }
        prewarm()
        current = (text, id, focus, confidence, candidates, ps2Disc)
        guard ready, let web else { pending = (text, id, focus, confidence, candidates, ps2Disc); return }
        var message: [String: Any] = ["type": "nihongo:play-study:text", "text": text]
        if let id { message["id"] = id }
        if let ps2Disc { message["game"] = ["system": "ps2", "id": ps2Disc] }
        if let focus, focus >= 0, focus < (text as NSString).length { message["focus"] = focus }
        if let confidence, confidence.isFinite { message["confidence"] = min(1, max(0, confidence)) }
        let others = candidates.map { String($0.prefix(ShellStudy.maximumText)) }.filter { !$0.isEmpty && $0 != text }
        if !others.isEmpty { message["candidates"] = Array(others.prefix(8)) }
        guard let data = try? ShellJSON.data(message),
              let json = String(data: data, encoding: .utf8) else { return }
        web.evaluateJavaScript("window.postMessage(\(json), \"*\")")
    }

    func sendPicture(_ image: String, id: String, focus: CGPoint? = nil, ps2Disc: String? = nil) {
        guard pictures, ready, web != nil else { return }
        var message: [String: Any] = ["type": "nihongo:play-study:picture", "id": id, "image": image]
        if let ps2Disc { message["game"] = ["system": "ps2", "id": ps2Disc] }
        if let focus, focus.x.isFinite, focus.y.isFinite {
            message["focus"] = ["x": Double(min(1, max(0, focus.x))), "y": Double(min(1, max(0, focus.y)))]
        }
        pagePictureID = id
        post(message)
    }

    private func updatePictures(_ body: [String: Any]) {
        let value = (body["pictures"] as? NSNumber).map { CFGetTypeID($0) == CFBooleanGetTypeID() && $0.boolValue } ?? false
        setPictures(value)
    }

    private func setPictures(_ value: Bool) {
        guard value != pictures else { return }
        pictures = value
        panel?.picturesChanged()
    }

    private var wantsAccount = false
    func showAccount() {
        prewarm()
        guard ready, let web else { wantsAccount = true; return }
        wantsAccount = false
        web.evaluateJavaScript("window.postMessage({type:\"nihongo:play-study:account\"}, \"*\")")
    }

    static let authCallbackScheme = "nwplayauth"
    private var authSession: ASWebAuthenticationSession?
    private let authAnchor = ShellAuthAnchor()

    func signInWithSafari(provider: String? = nil) {
        guard authSession == nil else { return }
        var parts = URLComponents(url: ShellStudy.origin.appendingPathComponent("play-auth"), resolvingAgainstBaseURL: false)!
        parts.queryItems = [URLQueryItem(name: "return", value: "\(Self.authCallbackScheme)://session")]
        if let provider, ["apple", "google", "email"].contains(provider) { parts.queryItems?.append(URLQueryItem(name: "provider", value: provider)) }
        guard let url = parts.url else { return }
        let session = ASWebAuthenticationSession(url: url, callbackURLScheme: Self.authCallbackScheme) { @Sendable [weak self] callback, error in
            Task { @MainActor [weak self] in
                self?.authSession = nil
                guard let self, error == nil, let callback else { self?.post(["type": "nihongo:play-study:sign-in-cancelled"]); return }
                self.adoptSession(from: callback)
            }
        }
        session.prefersEphemeralWebBrowserSession = false
        session.presentationContextProvider = authAnchor
        authSession = session
        session.start()
    }

    private func adoptSession(from callback: URL) {
        var values: [String: String] = [:]
        for pair in (callback.fragment ?? "").split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1).map { String($0).removingPercentEncoding ?? String($0) }
            if kv.count == 2 { values[kv[0]] = kv[1] }
        }
        if let hash = values["token_hash"] {
            post(["type": "nihongo:play-study:session", "tokenHash": hash, "otpType": values["type"] ?? "magiclink"])
        } else if let access = values["access_token"], let refresh = values["refresh_token"] {
            post(["type": "nihongo:play-study:session", "accessToken": access, "refreshToken": refresh])
        } else {
            post(["type": "nihongo:play-study:sign-in-cancelled"])
        }
    }

    private func post(_ message: [String: Any]) {
        guard let web, let data = try? ShellJSON.data(message), let json = String(data: data, encoding: .utf8) else { return }
        web.evaluateJavaScript("window.postMessage(\(json), \"*\")")
    }

    func requestSignOut() {
        guard ready else { return }
        post(["type": "nihongo:play-study:sign-out"])
    }

    func sendTheme() {
        guard ready, let web else { return }
        let message: [String: Any] = ["type": "nihongo:play-study:theme", "scheme": ShellTheme.isLight ? "light" : "dark",
                                      "palette": ShellTheme.webPalette]
        guard let data = try? ShellJSON.data(message), let json = String(data: data, encoding: .utf8) else { return }
        web.evaluateJavaScript("window.postMessage(\(json), \"*\")")
    }

    func userContentController(_ controller: WKUserContentController, didReceive message: WKScriptMessage) {
        guard message.frameInfo.isMainFrame, message.frameInfo.securityOrigin.host == ShellStudy.origin.host,
              let body = message.body as? [String: Any], let type = body["type"] as? String else { return }
        switch type {
        case "nihongo:play-study:ready":
            ready = true
            sendTheme()
            updatePictures(body)
            post(["type": "nihongo:play-study:account-state-request"])
        case "nihongo:play-study:account-state":
            ShellStudyAccount.shared.update(body)
            updatePictures(body)
            if wantsAccount { showAccount() }
            if replay {
                replay = false
                if pending == nil, panel != nil, let current { pending = current }
                panel?.pageReloaded()
            }
            if let pending { self.pending = nil; send(pending.text, id: pending.id, focus: pending.focus, confidence: pending.confidence, candidates: pending.candidates, ps2Disc: pending.ps2Disc) }
        case "nihongo:play-study:picture-blocks":
            guard pictures, let panel, let id = body["id"] as? String, id == panel.sessionID, let entries = body["blocks"] as? [Any] else { return }
            panel.showPictureBlocks(ShellStudyPictureBlocks.parse(entries))
        case "nihongo:play-study:close":
            panel?.finish()
        case "nihongo:play-study:sign-in":
            signInWithSafari(provider: body["provider"] as? String)
        case "nihongo:play-study:open":
            let allowed = ["/text-analysis", "/dictionary", "/grammar/rules", "/privacy"]
            guard let route = body["route"] as? String, route.hasPrefix("/"), allowed.contains(where: { route == $0 || route.hasPrefix($0 + "?") || route.hasPrefix($0 + "/") }),
                  let url = URL(string: route, relativeTo: ShellStudy.origin)?.absoluteURL, url.host == ShellStudy.origin.host else { return }
            UIApplication.shared.open(url)
        default:
            break
        }
    }

    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, decisionHandler: @escaping @MainActor (WKNavigationActionPolicy) -> Void) {
        guard let url = action.request.url else { decisionHandler(.cancel); return }
        if url.scheme == ShellStudy.page.scheme, url.host == ShellStudy.origin.host, url.port == ShellStudy.page.port { decisionHandler(.allow); return }
        if action.navigationType == .linkActivated, ["https", "mailto"].contains(url.scheme ?? "") { UIApplication.shared.open(url) }
        decisionHandler(.cancel)
    }

    func panelClosed() { current = nil; pending = nil }

    func webView(_ webView: WKWebView, didStartProvisionalNavigation navigation: WKNavigation!) {
        ready = false
        replay = true
        pagePictureID = nil
    }

    func webView(_ webView: WKWebView, didFail navigation: WKNavigation!, withError error: any Error) { loaded = false; ready = false; setPictures(false) }
    func webView(_ webView: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: any Error) { loaded = false; ready = false; setPictures(false) }
    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        loaded = false; ready = false; setPictures(false)
        if panel != nil { prewarm() }
    }
}

@MainActor
private final class ShellStudyPanel: UIViewController {
    private let image: UIImage?
    private let allBlocks: [ShellStudyBlock]
    private let filter: NWStudyTextFilter
    private var showEverything = false
    let sessionID = UUID().uuidString
    private var picture: String?
    private var pictureSent = false
    private var encodingPicture = false
    private var pictureBlocks: [ShellStudyBlock]?
    private var sourceBlocks: [ShellStudyBlock] { pictureBlocks ?? allBlocks }
    private var blocks: [ShellStudyBlock] {
        showEverything || filter == .unfiltered ? sourceBlocks : sourceBlocks.filter { filter.containsTarget($0.text) }
    }
    private struct Item { let block: Int; let range: NSRange }
    private var items: [Item] {
        blocks.enumerated().flatMap { index, block in block.sentences.map { Item(block: index, range: $0) } }
    }
    private var selected = 0
    private let onClose: () -> Void
    private let account: Bool
    private let card = UIView()
    private let shot = ShellStudyShotView()
    private let navigator = UIView()
    private let previousButton = UIButton(type: .system)
    private let nextButton = UIButton(type: .system)
    private let counter = UILabel()
    private let hint = UILabel()
    private let close = UIButton(type: .system)
    private let empty = UIStackView()
    private var closed = false
    private var openingPlayed = false

    private let scan: ShellScanCapture?
    private let ps2Disc: String?

    init(image: UIImage?, picture: String? = nil, blocks: [ShellStudyBlock], filter: NWStudyTextFilter, onClose: @escaping () -> Void, account: Bool = false, scan: ShellScanCapture? = nil, ps2Disc: String? = nil) {
        self.scan = scan
        self.ps2Disc = ps2Disc
        self.image = image
        self.picture = picture
        self.allBlocks = blocks
        self.filter = filter
        self.onClose = onClose
        self.account = account
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .overFullScreen
        modalTransitionStyle = .crossDissolve
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = account ? UIColor(white: 0, alpha: 0.25) : UIColor(ShellTheme.stage)
        card.backgroundColor = UIColor(ShellTheme.panel).withAlphaComponent(0.98)
        card.layer.cornerRadius = 22
        card.layer.cornerCurve = .continuous
        card.clipsToBounds = true
        view.addSubview(card)

        var closeConfig = UIButton.Configuration.plain()
        closeConfig.image = UIImage(systemName: "xmark.circle.fill", withConfiguration: UIImage.SymbolConfiguration(pointSize: 26))
        closeConfig.baseForegroundColor = UIColor(white: 1, alpha: 0.75)
        close.configuration = closeConfig
        close.accessibilityLabel = L("Riprendi il gioco")
        close.addAction(UIAction { [weak self] _ in self?.finish() }, for: .touchUpInside)

        let study = ShellStudyWeb.shared
        study.prewarm()
        let web = study.web!
        web.removeFromSuperview()
        study.panel = self
        web.translatesAutoresizingMaskIntoConstraints = false
        card.addSubview(web)
        NSLayoutConstraint.activate([
            web.topAnchor.constraint(equalTo: card.topAnchor),
            web.leadingAnchor.constraint(equalTo: card.leadingAnchor),
            web.trailingAnchor.constraint(equalTo: card.trailingAnchor),
            web.bottomAnchor.constraint(equalTo: card.bottomAnchor),
        ])

        if account {
            study.showAccount()
            let tap = UITapGestureRecognizer(target: self, action: #selector(backgroundTap(_:)))
            tap.cancelsTouchesInView = false
            view.addGestureRecognizer(tap)
            return
        }

        shot.image = image
        shot.onTap = { [weak self] point in self?.tapped(at: point) }
        shot.onSwipe = { [weak self] forward in self?.move(forward ? 1 : -1) }
        shot.isAccessibilityElement = false
        view.addSubview(shot)

        for (button, symbol, label, step) in [(previousButton, "chevron.left", L("Frase precedente"), -1), (nextButton, "chevron.right", L("Frase successiva"), 1)] {
            var config = UIButton.Configuration.plain()
            config.image = UIImage(systemName: symbol, withConfiguration: UIImage.SymbolConfiguration(pointSize: 17, weight: .semibold))
            config.baseForegroundColor = UIColor(ShellTheme.ink)
            button.configuration = config
            button.accessibilityLabel = label
            button.addAction(UIAction { [weak self] _ in self?.move(step) }, for: .touchUpInside)
        }
        counter.font = .monospacedDigitSystemFont(ofSize: 15, weight: .semibold)
        counter.textColor = UIColor(ShellTheme.ink)
        counter.textAlignment = .center
        hint.font = .systemFont(ofSize: 12)
        hint.textColor = UIColor(ShellTheme.muted)
        hint.textAlignment = .center
        hint.numberOfLines = 2
        hint.adjustsFontSizeToFitWidth = true
        hint.text = L("Tocca una parola sull'immagine per studiarla.")
        for subview in [previousButton, counter, nextButton, hint, close] { navigator.addSubview(subview) }
        view.addSubview(navigator)

        empty.axis = .vertical
        empty.spacing = 14
        empty.alignment = .center
        empty.isLayoutMarginsRelativeArrangement = true
        empty.layoutMargins = UIEdgeInsets(top: 24, left: 24, bottom: 24, right: 24)
        card.addSubview(empty)

        let tap = UITapGestureRecognizer(target: self, action: #selector(backgroundTap(_:)))
        tap.cancelsTouchesInView = false
        view.addGestureRecognizer(tap)

        if ShellOpeningStyle.stored.isAnimated && !UIAccessibility.isReduceMotionEnabled { card.alpha = 0 }
        sendPictureIfWanted()
        select(0, focus: nil)
    }

    private func sendPictureIfWanted() {
        let study = ShellStudyWeb.shared
        guard !account, !closed, !pictureSent, study.pictures, let image else { return }
        if let picture {
            pictureSent = true
            study.sendPicture(picture, id: sessionID, ps2Disc: ps2Disc)
            return
        }
        guard !encodingPicture else { return }
        encodingPicture = true
        let frame = StudyFrame(image)
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let encoded = ShellStudyPicture.encode(frame.image)
            DispatchQueue.main.async { [weak self] in
                MainActor.assumeIsolated {
                    guard let self else { return }
                    self.encodingPicture = false
                    guard ShellStudyWeb.shared.pictures, let encoded else { return }
                    self.picture = encoded
                    self.sendPictureIfWanted()
                }
            }
        }
    }

    func pageReloaded() {
        guard !account, !closed, ShellStudyWeb.shared.pagePictureID != sessionID else { return }
        pictureSent = false
        sendPictureIfWanted()
    }

    func picturesChanged() {
        guard !account, !closed else { return }
        if ShellStudyWeb.shared.pictures { sendPictureIfWanted(); return }
        picture = nil
        pictureSent = false
        guard pictureBlocks != nil else { return }
        pictureBlocks = nil
        select(0, focus: nil)
    }

    func showPictureBlocks(_ found: [(text: String, area: CGRect)]) {
        guard !account, !closed else { return }
        let read = found.map { ShellStudy.pictureBlock(text: $0.text, area: $0.area) }.filter { !$0.lines.isEmpty }
        guard read.contains(where: { showEverything || filter == .unfiltered || filter.containsTarget($0.text) }) else { return }
        pictureBlocks = read
        select(0, focus: nil, sending: false)
    }

#if NW_TOOLS_DEV_IMPORT
    func devTap(_ point: CGPoint) { tapped(at: point) }
#endif

    private func select(_ index: Int, focus: Int?, sending: Bool = true) {
        let blocks = self.blocks, items = self.items
        let hasText = !items.isEmpty
        ShellStudyWeb.shared.web?.isHidden = !hasText
        empty.isHidden = hasText
        previousButton.isHidden = !hasText || items.count < 2
        nextButton.isHidden = !hasText || items.count < 2
        counter.isHidden = !hasText
        hint.isHidden = !hasText
        guard hasText else {
            shot.blocks = []
            shot.selected = nil
            shot.highlights = []
            fillEmptyState()
            return
        }
        selected = max(0, min(index, items.count - 1))
        let item = items[selected], block = blocks[item.block]
        shot.blocks = blocks.map(\.area)
        shot.selected = item.block
        shot.highlights = block.rectangles(for: item.range)
        counter.text = items.count > 1 ? L("Frase %ld di %ld", selected + 1, items.count) : L("Testo riconosciuto")
        previousButton.isEnabled = selected > 0
        nextButton.isEnabled = selected < items.count - 1
        UIAccessibility.post(notification: .announcement, argument: counter.text)
        guard sending else { return }
        let fromPicture = pictureBlocks != nil
        if let scan, let focus, !showEverything, !fromPicture {
            let start = blocks.prefix(item.block).reduce(0) { $0 + ($1.text as NSString).length + 1 }
            ShellSaves.shared.setFocus(scan, start + item.range.location + focus)
        }
        let sentenceIndex = block.sentences.firstIndex(where: { NSEqualRanges($0, item.range) }) ?? 0
        ShellStudyWeb.shared.send((block.text as NSString).substring(with: item.range), id: sessionID, focus: focus,
                                  confidence: fromPicture ? nil : block.confidence(for: item.range),
                                  candidates: fromPicture ? [] : block.candidates(forSentence: sentenceIndex), ps2Disc: ps2Disc)
    }

    private func move(_ step: Int) {
        let target = selected + step
        guard target >= 0, target < items.count else { return }
        ShellKeyTap.play(ShellKeyTap.current, 0.4)
        select(target, focus: nil)
    }

    private func tapped(at point: CGPoint) {
        if pictureBlocks == nil, pictureSent, let picture, ShellStudyWeb.shared.pictures {
            ShellStudyWeb.shared.sendPicture(picture, id: sessionID, focus: point, ps2Disc: ps2Disc)
        }
        let blocks = self.blocks
        guard !blocks.isEmpty else { return }
        let scored = blocks.enumerated().map { index, block -> (Int, CGFloat) in
            let area = block.area.insetBy(dx: -0.02, dy: -0.02)
            if area.contains(point) { return (index, 0) }
            let dx = max(area.minX - point.x, 0, point.x - area.maxX), dy = max(area.minY - point.y, 0, point.y - area.maxY)
            return (index, hypot(dx, dy))
        }
        guard let (index, distance) = scored.min(by: { $0.1 < $1.1 }), distance < 0.08 else { return }
        ShellKeyTap.play(ShellKeyTap.current, 0.4)
        let items = self.items
        let offset = blocks[index].focus(at: point)
        let sentence = items.firstIndex { item in item.block == index && (offset.map { NSLocationInRange($0, item.range) } ?? false) }
            ?? items.firstIndex { $0.block == index } ?? 0
        select(sentence, focus: offset.map { $0 - items[sentence].range.location })
    }

    private func fillEmptyState() {
        empty.arrangedSubviews.forEach { $0.removeFromSuperview() }
        let icon = UIImageView(image: UIImage(systemName: "text.viewfinder", withConfiguration: UIImage.SymbolConfiguration(pointSize: 34, weight: .light)))
        icon.tintColor = UIColor(ShellTheme.muted)
        let title = UILabel()
        title.font = .systemFont(ofSize: 17, weight: .semibold)
        title.textColor = UIColor(ShellTheme.ink)
        title.textAlignment = .center
        title.numberOfLines = 0
        let body = UILabel()
        body.font = .systemFont(ofSize: 14)
        body.textColor = UIColor(ShellTheme.muted)
        body.textAlignment = .center
        body.numberOfLines = 0
        let filteredOut = !sourceBlocks.isEmpty && !showEverything
        title.text = filteredOut ? L("Nessun testo giapponese in questa schermata") : L("Nessun testo trovato in questa schermata")
        body.text = filteredOut ? L("Sono stati riconosciuti solo numeri, lettere latine o simboli.")
                                : L("Metti in pausa quando il testo è ben visibile, per esempio durante un dialogo.")
        for subview in [icon, title, body] { empty.addArrangedSubview(subview) }
        if filteredOut {
            var config = UIButton.Configuration.filled()
            config.title = L("Mostra tutto il testo riconosciuto")
            config.baseBackgroundColor = UIColor(ShellTheme.gold)
            config.baseForegroundColor = UIColor(ShellTheme.onGold)
            config.cornerStyle = .capsule
            empty.addArrangedSubview(UIButton(configuration: config, primaryAction: UIAction { [weak self] _ in
                self?.showEverything = true
                self?.select(0, focus: nil)
            }))
        }
        var resume = UIButton.Configuration.plain()
        resume.title = L("Riprendi il gioco")
        resume.baseForegroundColor = UIColor(ShellTheme.ink)
        empty.addArrangedSubview(UIButton(configuration: resume, primaryAction: UIAction { [weak self] _ in self?.finish() }))
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let bounds = view.bounds, safe = view.safeAreaInsets
        if account {
            let width = min(560, bounds.width - safe.left - safe.right - 16)
            card.frame = CGRect(x: (bounds.width - width) / 2, y: safe.top + 8, width: width, height: bounds.height - safe.top - safe.bottom - 16)
            return
        }
        let aspect: CGFloat = {
            guard let size = image?.size, size.width > 0, size.height > 0 else { return 4.0 / 3.0 }
            return size.width / size.height
        }()
        let navigatorHeight: CGFloat = 76
        if bounds.width > bounds.height {
            let cardWidth = min(520, bounds.width * 0.46)
            card.frame = CGRect(x: bounds.width - safe.right - cardWidth - 8, y: safe.top + 8, width: cardWidth, height: bounds.height - safe.top - safe.bottom - 16)
            let left = CGRect(x: safe.left + 8, y: safe.top + 8, width: card.frame.minX - safe.left - 16, height: bounds.height - safe.top - safe.bottom - 16)
            let shotHeight = min(left.height - navigatorHeight, left.width / aspect)
            let shotWidth = shotHeight * aspect
            shot.frame = CGRect(x: left.midX - shotWidth / 2, y: left.minY + (left.height - navigatorHeight - shotHeight) / 2, width: shotWidth, height: shotHeight)
            navigator.frame = CGRect(x: left.minX, y: shot.frame.maxY, width: left.width, height: navigatorHeight)
        } else {
            let width = bounds.width - 16
            let shotHeight = min(width / aspect, bounds.height * 0.34)
            let shotWidth = shotHeight * aspect
            shot.frame = CGRect(x: (bounds.width - shotWidth) / 2, y: safe.top + 8, width: shotWidth, height: shotHeight)
            navigator.frame = CGRect(x: 8, y: shot.frame.maxY, width: width, height: navigatorHeight)
            card.frame = CGRect(x: 8, y: navigator.frame.maxY, width: width, height: bounds.height - safe.bottom - 8 - navigator.frame.maxY)
        }
        let nav = navigator.bounds
        close.frame = CGRect(x: nav.width - 44, y: 2, width: 44, height: 44)
        previousButton.frame = CGRect(x: 0, y: 2, width: 44, height: 44)
        nextButton.frame = CGRect(x: close.frame.minX - 48, y: 2, width: 44, height: 44)
        counter.frame = CGRect(x: previousButton.frame.maxX, y: 2, width: nextButton.frame.minX - previousButton.frame.maxX, height: 44)
        hint.frame = CGRect(x: 8, y: 46, width: nav.width - 16, height: 28)
        empty.frame = card.bounds
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        if !account { ShellPlayClock.shared.study(shown: true) }
        playOpening()
    }

    private func playOpening() {
        guard !openingPlayed, !account else { return }
        openingPlayed = true
        let style = ShellOpeningStyle.stored
        guard style.isAnimated, !UIAccessibility.isReduceMotionEnabled else { card.alpha = 1; return }
        let size = view.bounds.size
        let start: CGPoint
        if let tapped = ShellStudyOrigin.compass, let window = view.window {
            let local = view.convert(tapped, from: window.coordinateSpace)
            start = CGPoint(x: local.midX, y: local.midY)
        } else {
            let frames = ShellPadGeometry.frames(size: size, safe: view.safeAreaInsets)
            start = frames.landscape ? CGPoint(x: frames.chromeRight.midX, y: frames.chromeRight.midY)
                                     : CGPoint(x: frames.chromeRight.maxX - 23, y: frames.chromeRight.midY)
        }
        ShellStudyOrigin.compass = nil
        let duration = ShellOpeningTiming.current
        let cardFrame = card.frame
        var host: UIHostingController<ShellStudyOpeningView>?
        if let at = style.revealStart {
            DispatchQueue.main.asyncAfter(deadline: .now() + duration * at) { [weak self] in
                guard let self else { return }
                let point = self.card.convert(style.revealPoint(card: cardFrame), from: self.view)
                ShellOpeningCardReveal.reveal(self.card, style: style, from: point, duration: duration * style.revealSpan)
            }
        }
        let opening = ShellStudyOpeningView(style: style, duration: duration, canvas: size, start: start,
                                            startLogo: ShellPadGeometry.chromeButton - 6, card: cardFrame, colors: .current) { [weak self] in
            UserDefaults.standard.set(true, forKey: ShellOpeningTiming.hasOpenedKey)
            if style.revealStart == nil { self?.revealCard(from: CGPoint(x: cardFrame.minX + 55, y: cardFrame.minY + 40), duration: 0.32) }
            UIView.animate(withDuration: 0.22, animations: { host?.view.alpha = 0 }) { _ in
                host?.view.removeFromSuperview(); host?.removeFromParent()
            }
        }
        let controller = UIHostingController(rootView: opening)
        controller.view.backgroundColor = .clear
        controller.view.isUserInteractionEnabled = false
        controller.view.frame = view.bounds
        addChild(controller)
        view.addSubview(controller.view)
        controller.didMove(toParent: self)
        host = controller
    }

    private func revealCard(from point: CGPoint, duration: TimeInterval) {
        guard card.alpha < 1 else { return }
        let origin = card.convert(point, from: view)
        let b = card.bounds
        let reach = [CGPoint(x: b.minX, y: b.minY), CGPoint(x: b.maxX, y: b.minY), CGPoint(x: b.minX, y: b.maxY), CGPoint(x: b.maxX, y: b.maxY)]
            .map { hypot($0.x - origin.x, $0.y - origin.y) }.max() ?? max(b.width, b.height)
        let mask = CAShapeLayer()
        let from = UIBezierPath(arcCenter: origin, radius: 1, startAngle: 0, endAngle: .pi * 2, clockwise: true).cgPath
        let to = UIBezierPath(arcCenter: origin, radius: reach + 2, startAngle: 0, endAngle: .pi * 2, clockwise: true).cgPath
        mask.path = to
        card.layer.mask = mask
        card.alpha = 1
        CATransaction.begin()
        CATransaction.setCompletionBlock { [weak self] in self?.card.layer.mask = nil }
        let grow = CABasicAnimation(keyPath: "path")
        grow.fromValue = from
        grow.toValue = to
        grow.duration = max(0.18, duration)
        grow.timingFunction = CAMediaTimingFunction(controlPoints: 0.2, 0.9, 0.25, 1)
        mask.add(grow, forKey: "reveal")
        CATransaction.commit()
    }

    @objc private func backgroundTap(_ gesture: UITapGestureRecognizer) {
        let point = gesture.location(in: view)
        if account { if !card.frame.contains(point) { finish() }; return }
        if !card.frame.contains(point), !shot.frame.contains(point), !navigator.frame.contains(point) { finish() }
    }

    func finish() {
        guard !closed else { return }
        closed = true
        dismiss(animated: true) { [onClose] in
            Self.detachPage()
            onClose()
        }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        guard isBeingDismissed || presentingViewController == nil else { return }
        if !account { ShellPlayClock.shared.study(shown: false) }
        guard !closed else { return }
        closed = true
        Self.detachPage()
        onClose()
    }

    private static func detachPage() {
        let study = ShellStudyWeb.shared
        study.web?.isHidden = false
        study.web?.removeFromSuperview()
        study.panel = nil
        study.panelClosed()
    }
}

private final class ShellStudyShotView: UIView {
    var image: UIImage? { didSet { imageView.image = image } }
    var blocks: [CGRect] = [] { didSet { redraw() } }
    var selected: Int? { didSet { redraw() } }
    var highlights: [CGRect] = [] { didSet { redraw() } }
    var onTap: ((CGPoint) -> Void)?
    var onSwipe: ((Bool) -> Void)?
    private let imageView = UIImageView()
    private var outlines: [CAShapeLayer] = []

    override init(frame: CGRect) {
        super.init(frame: frame)
        imageView.contentMode = .scaleAspectFit
        imageView.layer.cornerRadius = 12
        imageView.layer.cornerCurve = .continuous
        imageView.clipsToBounds = true
        addSubview(imageView)
        addGestureRecognizer(UITapGestureRecognizer(target: self, action: #selector(tap(_:))))
        for direction in [UISwipeGestureRecognizer.Direction.left, .right] {
            let swipe = UISwipeGestureRecognizer(target: self, action: #selector(swipe(_:)))
            swipe.direction = direction
            addGestureRecognizer(swipe)
        }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private var imageRect: CGRect {
        guard let size = image?.size, size.width > 0, size.height > 0, bounds.width > 0, bounds.height > 0 else { return bounds }
        let scale = min(bounds.width / size.width, bounds.height / size.height)
        let width = size.width * scale, height = size.height * scale
        return CGRect(x: (bounds.width - width) / 2, y: (bounds.height - height) / 2, width: width, height: height)
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        imageView.frame = bounds
        redraw()
    }

    private func redraw() {
        outlines.forEach { $0.removeFromSuperlayer() }
        outlines.removeAll()
        let rect = imageRect
        let accent = UIColor(ShellTheme.gold)
        for (index, area) in blocks.enumerated() {
            let frame = CGRect(x: rect.minX + area.minX * rect.width, y: rect.minY + area.minY * rect.height,
                               width: area.width * rect.width, height: area.height * rect.height).insetBy(dx: -3, dy: -3)
            let layer = CAShapeLayer()
            layer.path = UIBezierPath(roundedRect: frame, cornerRadius: 5).cgPath
            let active = index == selected
            layer.strokeColor = (active ? accent : UIColor(white: 1, alpha: 0.55)).cgColor
            layer.fillColor = (active ? accent.withAlphaComponent(0.06) : UIColor(white: 1, alpha: 0.05)).cgColor
            layer.lineWidth = active ? 1.5 : 1
            if !active { layer.lineDashPattern = [4, 3] }
            self.layer.addSublayer(layer)
            outlines.append(layer)
        }
        for area in highlights {
            let frame = CGRect(x: rect.minX + area.minX * rect.width, y: rect.minY + area.minY * rect.height,
                               width: area.width * rect.width, height: area.height * rect.height).insetBy(dx: -1.5, dy: -1.5)
            let layer = CAShapeLayer()
            layer.path = UIBezierPath(roundedRect: frame, cornerRadius: 3).cgPath
            layer.fillColor = accent.withAlphaComponent(0.30).cgColor
            layer.strokeColor = accent.cgColor
            layer.lineWidth = 1
            self.layer.addSublayer(layer)
            outlines.append(layer)
        }
    }

    @objc private func tap(_ gesture: UITapGestureRecognizer) {
        let rect = imageRect
        let point = gesture.location(in: self)
        guard rect.width > 0, rect.height > 0, rect.insetBy(dx: -12, dy: -12).contains(point) else { return }
        onTap?(CGPoint(x: (point.x - rect.minX) / rect.width, y: (point.y - rect.minY) / rect.height))
    }

    @objc private func swipe(_ gesture: UISwipeGestureRecognizer) {
        onSwipe?(gesture.direction == .left)
    }
}

private final class ShellAuthAnchor: NSObject, ASWebAuthenticationPresentationContextProviding {
    func presentationAnchor(for session: ASWebAuthenticationSession) -> ASPresentationAnchor {
        MainActor.assumeIsolated {
            let scene = UIApplication.shared.connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
            return scene?.keyWindow ?? ASPresentationAnchor()
        }
    }
}

@MainActor @objc(ShellStudyBridge) final class ShellStudyBridge: NSObject {
    @objc(presentFrom:image:resume:) static func present(from host: UIViewController, image: UIImage, resume: @escaping () -> Void) {
        ShellStudy.open(image: image, from: host, resume: resume)
    }
}

private final class StudyLines: @unchecked Sendable {
    let lines: [NWOpenOCRLine]
    init(_ lines: [NWOpenOCRLine]) { self.lines = lines }
}

private final class StudyFrame: @unchecked Sendable {
    let image: UIImage
    init(_ image: UIImage) { self.image = image }
}

private final class StudyJob: @unchecked Sendable {
    let image: UIImage
    let finish: () -> Void
    init(image: UIImage, finish: @escaping () -> Void) { self.image = image; self.finish = finish }
}

private final class WeakMessageHandler: NSObject, WKScriptMessageHandler {
    weak var target: (any WKScriptMessageHandler)?
    init(_ target: any WKScriptMessageHandler) { self.target = target }
    func userContentController(_ controller: WKUserContentController, didReceive message: WKScriptMessage) {
        target?.userContentController(controller, didReceive: message)
    }
}

enum ShellStudyScan {
    static func record(_ blocks: [ShellStudyBlock], image: UIImage) -> (record: [String: Any], frame: CGImage?)? {
        let text = ShellScanText.prefixUTF16(blocks.map(\.text).joined(separator: "\n"), 4000)
        guard !ShellScanText.normalized(text).isEmpty else { return nil }
        let frame = image.cgImage ?? UIGraphicsImageRenderer(size: image.size, format: { let f = UIGraphicsImageRendererFormat(); f.scale = image.scale; return f }())
            .image { _ in image.draw(at: .zero) }.cgImage
        let lines = blocks.flatMap(\.lines)
        let vertical = lines.filter { $0.bounds.height > $0.bounds.width * 1.5 }.count * 2 > lines.count
        var tokens: [[String: Any]] = []
        var offset = 0
        let limit = (text as NSString).length
        for block in blocks {
            for line in block.lines {
                let string = line.string as NSString
                for word in words(line.string) where offset + NSMaxRange(word.range) <= limit {
                    let local = word.range
                    let rects = line.rectangles(for: [NSValue(range: local)], text: line.string).compactMap { ($0 as? NSValue)?.cgRectValue }
                    let boxes = (rects.isEmpty ? [line.bounds] : rects).prefix(16).map { r -> [String: Double] in
                        let x = min(1, max(0, Double(r.minX))), y = min(1, max(0, Double(r.minY)))
                        return ["x": x, "y": y, "width": min(1 - x, max(0, Double(r.width))), "height": min(1 - y, max(0, Double(r.height)))]
                    }
                    var token: [String: Any] = ["start": offset + local.location, "end": offset + NSMaxRange(local), "surface": string.substring(with: local),
                                                "interactive": word.interactive, "boxes": boxes]
                    if let romaji = word.romaji { token["romaji"] = romaji }
                    if let reading = word.reading { token["ruby"] = [["text": string.substring(with: local), "ruby": reading]] }
                    tokens.append(token)
                }
                offset += string.length + 1
            }
        }
        let single = blocks.count == 1 && blocks[0].sentences.count == 1
        var record: [String: Any] = [
            "lang": "ja", "text": text, "ocrEngine": "vision", "orientation": vertical ? "vertical" : "horizontal",
            "candidates": single ? Array(blocks[0].candidates(forSentence: 0).prefix(8)) : [],
            "focus": NSNull(), "source": "image", "tokens": tokens,
            "confidence": lines.map(\.confidence).min().map { NSNumber(value: Double(min(1, max(0, $0)))) } ?? NSNull(),
        ]
        if let frame {
            record["frame"] = ["width": frame.width, "height": frame.height]
            record["hash"] = ShellScanImages.averageHash(frame) ?? NSNull()
        } else { record["hash"] = NSNull() }
        return (record, frame)
    }

    private static func words(_ line: String) -> [(range: NSRange, interactive: Bool, romaji: String?, reading: String?)] {
        let string = line as NSString
        guard string.length > 0, let tokenizer = CFStringTokenizerCreate(nil, line as CFString, CFRange(location: 0, length: string.length),
                                                                         kCFStringTokenizerUnitWordBoundary, Locale(identifier: "ja") as CFLocale) else { return [] }
        var result: [(NSRange, Bool, String?, String?)] = []
        while !CFStringTokenizerAdvanceToNextToken(tokenizer).isEmpty {
            let r = CFStringTokenizerGetCurrentTokenRange(tokenizer)
            let range = NSRange(location: r.location, length: r.length)
            let surface = string.substring(with: range)
            guard !surface.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { continue }
            let japanese = NWJapaneseStudyText.containsJapanese(surface)
            let latin = (CFStringTokenizerCopyCurrentTokenAttribute(tokenizer, kCFStringTokenizerAttributeLatinTranscription) as? String).flatMap { $0.isEmpty ? nil : $0 }
            var reading: String?
            if japanese, let latin, surface.unicodeScalars.contains(where: { (0x4E00...0x9FFF).contains($0.value) || (0x3400...0x4DBF).contains($0.value) }) {
                let kana = NSMutableString(string: latin)
                if CFStringTransform(kana, nil, kCFStringTransformLatinHiragana, false), !(kana as String).unicodeScalars.contains(where: { $0.isASCII && $0.properties.isAlphabetic }) {
                    reading = kana as String
                }
            }
            result.append((range, japanese, japanese ? latin : nil, reading))
        }
        return result
    }
}
