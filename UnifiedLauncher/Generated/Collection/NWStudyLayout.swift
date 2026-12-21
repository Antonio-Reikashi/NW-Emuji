import CoreGraphics

struct NWStudyInsets:Equatable {
    var top:CGFloat=0
    var left:CGFloat=0
    var bottom:CGFloat=0
    var right:CGFloat=0
}
struct NWStudyLayout {
    let viewport:CGRect
    let card:CGRect
    let study:CGPoint
    let account:CGPoint
    let grammar:CGPoint
    let dictionary:CGPoint
    let settings:CGPoint
    let diameter:CGFloat
    let portrait:Bool

    static func portraitViewport(_ canvas:CGSize,aspect:CGFloat,insets:NWStudyInsets)->CGRect {
        let availableWidth=max(120,canvas.width-insets.left-insets.right-32)
        let height=min(availableWidth/max(0.1,aspect),canvas.height*0.40)
        let width=height*aspect
        let center=(insets.left+canvas.width-insets.right)/2
        return CGRect(x:center-width/2,y:max(20,insets.top)+72,width:width,height:height)
    }
    init(canvas:CGSize,gameRect:CGRect,insets:NWStudyInsets=NWStudyInsets(),buttonSize:CGFloat=54,buttonY:CGFloat=0.20) {
        portrait=canvas.height>canvas.width
        let available=canvas.width-insets.left-insets.right-24
        diameter=min(portrait ? max(44,available-250) : 64,min(84,max(44,buttonSize)))
        if portrait {
            viewport=Self.portraitViewport(canvas,aspect:gameRect.width/max(1,gameRect.height),insets:insets)
            let first=insets.left+34
            let last=canvas.width-insets.right-12-diameter/2
            let step=44+max(6,(available-220-diameter)/5)
            let row=max(20,insets.top)+28
            account=CGPoint(x:first+step,y:row)
            grammar=CGPoint(x:first+step*2,y:row)
            dictionary=CGPoint(x:first+step*3,y:row)
            settings=CGPoint(x:first+step*4,y:row)
            study=CGPoint(x:last,y:row)
            let top=viewport.maxY+18
            card=CGRect(x:insets.left+12,y:top,width:max(120,canvas.width-insets.left-insets.right-24),height:max(120,canvas.height-insets.bottom-12-top))
        }else{
            viewport=gameRect
            let left=max(32,insets.left+26),right=canvas.width-max(32,insets.right+26)
            let top=max(8,insets.top)+22
            account=CGPoint(x:left,y:top+58)
            grammar=CGPoint(x:left,y:top+116)
            dictionary=CGPoint(x:left,y:canvas.height-max(8,insets.bottom)-20)
            settings=CGPoint(x:right,y:top)
            let minY=top+22+diameter/2+8
            let maxY=max(minY,canvas.height-max(8,insets.bottom)-256-diameter/2)
            study=CGPoint(x:right,y:min(maxY,max(minY,buttonY*canvas.height)))
            let leftInset=max(76,insets.left+68),rightInset=max(76,insets.right+68)
            let width=min(1100,max(120,canvas.width-leftInset-rightInset))
            let center=(leftInset+canvas.width-rightInset)/2
            card=CGRect(x:center-width/2,y:insets.top+12,width:width,height:max(120,canvas.height-insets.top-insets.bottom-24))
        }
    }
}
