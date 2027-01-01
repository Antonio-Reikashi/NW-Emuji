// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

let languages = ["ja", "en", "fr", "de", "it", "es", "zh-Hans", "ko", "nl", "pt", "ru", "zh-Hant"]
let codes = CommandLine.arguments.dropFirst()
guard !codes.isEmpty else {
    print("usage: cldr_country_names CODE...")
    exit(2)
}
var lines = ["# code\t" + languages.joined(separator: "\t")]
for code in codes {
    var row = [code]
    for language in languages {
        let name = Locale(identifier: language).localizedString(forRegionCode: code) ?? ""
        row.append(name == code ? "" : name)
    }
    lines.append(row.joined(separator: "\t"))
}
print(lines.joined(separator: "\n"))
