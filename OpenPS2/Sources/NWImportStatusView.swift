// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct NWImportStatusView:View {
    @ObservedObject var incoming:NWPlayerIncoming
    let retry:()->Void
    var body:some View {
        if incoming.running || !incoming.message.isEmpty || incoming.paused {
            VStack(alignment:.leading,spacing:10){
                Text(verbatim:incoming.message.isEmpty ? L("Importazione in pausa"):incoming.message)
                    .font(.custom("Georgia",size:15)).fixedSize(horizontal:false,vertical:true)
                if incoming.running {
                    ProgressView(value:incoming.fraction).tint(.purple).accessibilityIdentifier("nw.player.incoming-progress")
                    if let fraction=incoming.fraction{Text(fraction,format:.percent.precision(.fractionLength(0))).monospacedDigit()}
                }
                if !incoming.detail.isEmpty{Text(verbatim:incoming.detail).font(.custom("Georgia",size:13)).foregroundStyle(.secondary)}
                if incoming.running {
                    Button(incoming.cancelling ? "Interruzione in corso…":"Interrompi importazione"){incoming.pause()}
                        .disabled(incoming.cancelling).accessibilityIdentifier("nw.player.incoming-cancel")
                }else if incoming.failed || incoming.paused {
                    Button("Riprova importazione",action:retry).accessibilityIdentifier("nw.player.incoming-retry")
                }
            }.padding(14).frame(maxWidth:.infinity,alignment:.leading)
                .background(.regularMaterial,in:RoundedRectangle(cornerRadius:16))
        }
    }
}
