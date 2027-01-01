import SwiftUI
import UIKit
import GameController
import AVFoundation

enum GamePlayerLayout {
    static func viewport(_ size:CGSize,aspect:CGFloat=160.0/144,insets:NWStudyInsets=NWStudyInsets(),physicalController:Bool=false)->CGRect {
        let portrait=size.height>size.width
        if physicalController {
            let rail=max(76,max(insets.left,insets.right)+60)
            let usableWidth=max(80,portrait ? size.width-insets.left-insets.right-16:size.width-rail*2)
            let top=portrait ? max(20,insets.top)+72:insets.top+8
            let usableHeight=max(80,size.height-top-insets.bottom-8)
            let width=min(usableWidth,usableHeight*aspect),height=width/aspect
            return CGRect(x:(size.width-width)/2,y:portrait ? top:top+(usableHeight-height)/2,width:width,height:height)
        }
        if portrait{return NWStudyLayout.portraitViewport(size,aspect:aspect,insets:insets)}
        let rail=max(168,max(insets.left,insets.right)+164)
        let width=max(120,min(size.width-rail*2,(size.height-insets.top-insets.bottom-24)*aspect))
        let height=width/aspect
        return CGRect(x:(size.width-width)/2,y:insets.top+(size.height-insets.top-insets.bottom-height)/2,width:width,height:height)
    }
}
