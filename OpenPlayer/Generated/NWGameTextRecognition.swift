// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nihon-go Wayfinder
import Foundation
import CoreGraphics
import Vision

struct NWOCRLine {
    var text: String
    var bounds: CGRect
    var recognized: VNRecognizedText?
    var sourceText: String? = nil
    var sourceBox: ((NSRange) -> CGRect?)? = nil
    var alternatives: [String] = []
    var consensusAlternatives: [String] = []
    var sourceConfidence: Float? = nil
    var readingConfidence: Float { recognized?.confidence ?? sourceConfidence ?? 1 }

    var rawText: String { sourceText ?? recognized?.string ?? text }
    func rawBox(_ range: NSRange) -> CGRect? {
        if let sourceBox { return sourceBox(range).flatMap(NWGameTextRecognition.visibleRect) }
        guard let recognized, let indices = Range(range, in: recognized.string),
              let box = try? recognized.boundingBox(for: indices) else { return nil }
        let b = box.boundingBox
        return NWGameTextRecognition.visibleRect(CGRect(x: b.minX, y: 1-b.maxY, width: b.width, height: b.height))
    }
    var geometry: NWStudyTextGeometry? {
        guard sourceBox != nil || recognized != nil else { return nil }
        return NWStudyTextGeometry(text: text, recognizedText: rawText, box: rawBox)
    }
    func replacingText(_ text: String) -> Self {
        var result = self; result.text = text; return result
    }
}

enum NWGameTextRecognition {
    typealias ReadingRanker = (String) -> Double
    struct Reading {
        let text: String
        let confidence: Float
    }

    static func visibleRect(_ rect:CGRect)->CGRect? {
        guard rect.origin.x.isFinite,rect.origin.y.isFinite,rect.width.isFinite,rect.height.isFinite,
              rect.width>0,rect.height>0 else{return nil}
        let visible=rect.intersection(CGRect(x:0,y:0,width:1,height:1))
        return visible.isNull || visible.isEmpty ? nil:visible
    }

    static func recognize(_ image: CGImage, rank: ReadingRanker? = nil,wholeWord:((String)->Bool)? = nil) throws -> [NWOCRLine] {
        let native=try observations(image,rank:rank,minimumHeight:nil)
        let uncertain=native.contains{NWJapaneseStudyText.containsJapanese($0.text) && ($0.readingConfidence)<0.5}
        if native.contains(where:{NWJapaneseStudyText.containsJapanese($0.text)}),!uncertain {
            return finish(separatePhysicalRows(recoverConsensusReadings(recoverTsuReadings(reconstruct(native),image:image,rank:rank),image:image,rank:rank,wholeWord:wholeWord)),image:image)
        }
        let scale = min(4, max(1, 1440 / Double(max(image.width, image.height))))
        let primary = scaled(image, by: scale, interpolation: .none) ?? image
        var lines = supplement(native,with:try observations(primary, rank: rank),rank:rank,wholeWord:wholeWord)
        let secondary = scaled(image, by: max(1, scale), interpolation: .high) ?? image
        if !lines.contains(where:{NWJapaneseStudyText.containsJapanese($0.text)}),
           let extra = try? observations(secondary, correction: true, rank: rank) {
            lines = supplement(lines, with: extra, rank: rank,wholeWord:wholeWord)
        }
        return finish(separatePhysicalRows(recoverConsensusReadings(recoverTsuReadings(reconstruct(lines),image:image,rank:rank),image:image,rank:rank,wholeWord:wholeWord)),image:image)
    }

    static func recognizeWithMissingCandidates(_ image:CGImage,rank:ReadingRanker? = nil,wholeWord:((String)->Bool)? = nil)throws->(lines:[NWOCRLine],candidates:[NWOCRLine]) {
        let lines=try recognize(image,rank:rank,wholeWord:wholeWord)
        var factor=1.0
        while largeMissingRowDomain(width:max(1,Int(Double(image.width)*factor)),height:max(1,Int(Double(image.height)*factor))) {factor*=0.5}
        let proposalImage=factor<1 ? (scaled(image,by:factor,interpolation:.none) ?? image):image
        var candidates:[NWOCRLine]=[]
        _=recoverAdditionalMissingRows(lines,image:proposalImage,onCandidate:{proposal in
            let japanese=proposal.text.filter{NWJapaneseStudyText.component(String($0))}.count
            guard candidates.count<8,(2...16).contains(proposal.text.count),japanese>=2,proposal.text.count-japanese<=2,
                  !candidates.contains(where:{sameRow($0.bounds,proposal.bounds) && area($0.bounds.intersection(proposal.bounds))/max(area($0.bounds),area(proposal.bounds))>0.65})else{return}
            candidates.append(proposal)
        })
        return(lines,candidates)
    }

    private static func finish(_ rows:[NWOCRLine],image:CGImage)->[NWOCRLine] {
        verifiedIconReadings(recoverFadedDisplayRows(recoverMissingRows(rows,image:image),image:image),image:image)
    }

    static func largeMissingRowDomain(width:Int,height:Int)->Bool {
        width>768 || height>576 || width*height>500_000
    }
    private static func fadedRowCandidate(_ row:NWOCRLine)->Bool {
        !NWJapaneseStudyText.containsJapanese(row.text) && row.readingConfidence<=0.31 &&
            (2...64).contains(row.text.count) && row.text.filter({"・…⋯".contains($0)}).count>=2 &&
            row.text.filter({$0.isASCII && $0.isLetter}).count<=1
    }
    private static func visibleReadingKey(_ text:String)->String {
        String(text.filter{$0.isLetter || $0.isNumber || NWJapaneseStudyText.component(String($0))})
    }
    static func confirmedFadedRow(_ original:NWOCRLine,first:[NWOCRLine],second:[NWOCRLine],corrected:[NWOCRLine])->NWOCRLine {
        guard fadedRowCandidate(original)else{return original}
        for candidate in first {
            let key=visibleReadingKey(candidate.text),intersection=original.bounds.intersection(candidate.bounds)
            guard candidate.readingConfidence>=0.3,key.count>=2,key.count<=64,
                  key.allSatisfy({NWJapaneseStudyText.component(String($0))}),
                  sameRow(original.bounds,candidate.bounds),!intersection.isNull,
                  area(intersection)/min(area(original.bounds),area(candidate.bounds))>=0.65,
                  second.contains(where:{$0.readingConfidence>=0.3 && visibleReadingKey($0.text)==key && sameRow($0.bounds,candidate.bounds) && area($0.bounds.intersection(candidate.bounds))/max(area($0.bounds),area(candidate.bounds))>=0.65}),
                  corrected.contains(where:{$0.readingConfidence>=0.8 && visibleReadingKey($0.text)==key && sameRow($0.bounds,candidate.bounds)})else{continue}
            return candidate
        }
        return original
    }
    private static func recoverFadedDisplayRows(_ rows:[NWOCRLine],image:CGImage)->[NWOCRLine] {
        guard largeMissingRowDomain(width:image.width,height:image.height)else{return rows}
        let anchors=rows.filter{NWJapaneseStudyText.containsJapanese($0.text)}
        guard !anchors.isEmpty else{return rows}
        var result=rows
        for (index,row)in rows.enumerated()where fadedRowCandidate(row) {
            guard let anchor=anchors.filter({nearbyTextRow(row.bounds,$0.bounds)}).min(by:{abs($0.bounds.midY-row.bounds.midY)<abs($1.bounds.midY-row.bounds.midY)})else{continue}
            let union=row.bounds.union(anchor.bounds),h=max(row.bounds.height,anchor.bounds.height)
            let normalized=union.insetBy(dx:-h*0.5*Double(image.height)/Double(image.width),dy:-h*0.4)
            let measured=CGRect(x:normalized.minX*Double(image.width),y:normalized.minY*Double(image.height),width:normalized.width*Double(image.width),height:normalized.height*Double(image.height)).integral
            let left=floor(measured.minX/2)*2,top=floor(measured.minY/2)*2
            let right=ceil(measured.maxX/2)*2,bottom=ceil(measured.maxY/2)*2
            let rect=CGRect(x:left,y:top,width:right-left,height:bottom-top).intersection(CGRect(x:0,y:0,width:image.width,height:image.height))
            guard rect.width>=24,rect.height>=12,rect.width<=1200,rect.height<=300,
                  let crop=image.cropping(to:rect),let down=scaled(crop,by:0.5,interpolation:.none)else{return rows}
            func mapped(_ local:[NWOCRLine])->[NWOCRLine] {
                let sx=rect.width/Double(image.width),sy=rect.height/Double(image.height),ox=rect.minX/Double(image.width),oy=rect.minY/Double(image.height)
                func map(_ box:CGRect)->CGRect {CGRect(x:ox+box.minX*sx,y:oy+box.minY*sy,width:box.width*sx,height:box.height*sy)}
                return local.map{line in NWOCRLine(text:line.text,bounds:map(line.bounds),recognized:nil,sourceText:line.rawText,sourceBox:{range in line.rawBox(range).flatMap{visibleRect(map($0))}},alternatives:line.alternatives,consensusAlternatives:line.consensusAlternatives,sourceConfidence:line.readingConfidence)}
            }
            guard let first=try? observations(crop,rank:nil),let second=try? observations(down,rank:nil),let third=try? observations(down,correction:true,rank:nil)else{return rows}
            let candidate=confirmedFadedRow(row,first:mapped(first),second:mapped(second),corrected:mapped(third))
            if candidate.text != row.text {result[index]=separatePhysicalRows(rows+[candidate]).last!}
            return result
        }
        return rows
    }

    static func needsMissingRowReview(_ rows:[NWOCRLine],width:Int,height:Int)->Bool {
        let japanese=rows.filter{NWJapaneseStudyText.containsJapanese($0.text)}
        guard !japanese.isEmpty,width>0,height>0,width<=768,height<=576,width*height<=500_000 else{return false}
        if max(width,height)<=384{return true}
        return rows.contains{row in
            !NWJapaneseStudyText.containsJapanese(row.text) && row.readingConfidence<=0.31 &&
            (2...64).contains(row.text.count) && japanese.contains{
                nearbyTextRow(row.bounds,$0.bounds) ||
                    (japanese.count<=12 && abs(row.bounds.midY-$0.bounds.midY)<=max(row.bounds.height,$0.bounds.height)*2)
            }
        }
    }

    private static func needsLegacyMissingRowReview(_ rows:[NWOCRLine],width:Int,height:Int)->Bool {
        let japanese=rows.filter{NWJapaneseStudyText.containsJapanese($0.text)}
        guard !japanese.isEmpty,width>0,height>0,width<=768,height<=576,width*height<=500_000 else{return false}
        if max(width,height)<=384{return true}
        return rows.contains{row in
            !NWJapaneseStudyText.containsJapanese(row.text) && row.readingConfidence<=0.31 &&
                (2...64).contains(row.text.count) && japanese.contains{nearbyTextRow(row.bounds,$0.bounds)}
        }
    }

    private static func nearbyTextRow(_ a:CGRect,_ b:CGRect)->Bool {
        let h=max(a.height,b.height),small=min(a.height,b.height)
        return small>0 && small/h>=0.5 && abs(a.minX-b.minX)<=h*2 &&
            abs(a.midY-b.midY)<=h*4
    }

    static func confirmedMissingRows(_ primary:[NWOCRLine],first:[NWOCRLine],second:[NWOCRLine],localContext:Bool = false,corrected:[NWOCRLine] = [])->[NWOCRLine] {
        var result=primary,added=0
        let anchors=primary.filter{NWJapaneseStudyText.containsJapanese($0.text)}
        guard !anchors.isEmpty else{return primary}
        for candidate in first {
            if localContext && second.contains(where:{other in
                other.text.count>candidate.text.count && compactText(other.text).contains(compactText(candidate.text)) &&
                sameRow(other.bounds,candidate.bounds) &&
                area(other.bounds.intersection(candidate.bounds))/max(1e-12,area(candidate.bounds))>0.65 &&
                other.bounds.width>candidate.bounds.width*1.2
            }) {continue}
            let thirdAgrees=corrected.contains{compactText($0.text)==compactText(candidate.text) && $0.readingConfidence>=0.8 && sameRow($0.bounds,candidate.bounds)}
            guard added<12,candidate.readingConfidence >= (localContext && thirdAgrees ? 0.3:0.5),candidate.text.count<=80,
                  candidate.text.filter({NWJapaneseStudyText.component(String($0))}).count>=2,
                  candidate.text.allSatisfy({!$0.isLetter || NWJapaneseStudyText.component(String($0))}),
                  anchors.contains(where:{nearbyTextRow(candidate.bounds,$0.bounds) ||
                      (localContext && abs(candidate.bounds.midY-$0.bounds.midY)<max(candidate.bounds.height,$0.bounds.height)*2 && min(candidate.bounds.height,$0.bounds.height)/max(candidate.bounds.height,$0.bounds.height)>=0.5)}),
                  second.contains(where:{other in
                      let intersection=other.bounds.intersection(candidate.bounds)
                      return other.readingConfidence>=0.3 && compactText(other.text)==compactText(candidate.text) &&
                          sameRow(other.bounds,candidate.bounds) && !intersection.isNull &&
                          area(intersection)/max(area(other.bounds),area(candidate.bounds))>=0.65
                  })else{continue}
            let matches=result.indices.filter{i in
                let intersection=result[i].bounds.intersection(candidate.bounds)
                return !intersection.isNull && area(intersection)/min(area(result[i].bounds),area(candidate.bounds))>0.2
            }
            if matches.count==1,let index=matches.first,
               !NWJapaneseStudyText.containsJapanese(result[index].text),result[index].readingConfidence<=0.31,
               (sameRow(result[index].bounds,candidate.bounds) || (localContext && result[index].bounds.height>candidate.bounds.height*2)) {
                result[index]=separatePhysicalRows(result+[candidate]).last!;added+=1
            } else if matches.isEmpty {
                let index=result.firstIndex{other in
                    sameRow(other.bounds,candidate.bounds) ? other.bounds.minX>candidate.bounds.minX : other.bounds.midY>candidate.bounds.midY
                } ?? result.endIndex
                let measured=separatePhysicalRows(result+[candidate]).last!
                result.insert(measured,at:index);added+=1
            }
        }
        return result
    }

    private static func recoverMissingRows(_ rows:[NWOCRLine],image:CGImage)->[NWOCRLine] {
        var result=rows
        if needsLegacyMissingRowReview(rows,width:image.width,height:image.height) {
            let a=sampledRows(image,scale:4),b=sampledRows(image,scale:2)
            result=confirmedMissingRows(rows,first:a,second:b)
        }
        return recoverAdditionalMissingRows(result,image:image)
    }

    private static func recoverAdditionalMissingRows(_ rows:[NWOCRLine],image:CGImage,onCandidate:((NWOCRLine)->Void)? = nil)->[NWOCRLine] {
        let candidateOnly=onCandidate != nil
        guard (max(image.width,image.height)>384 || candidateOnly),
              !largeMissingRowDomain(width:image.width,height:image.height),
              (needsMissingRowReview(rows,width:image.width,height:image.height) ||
                (candidateOnly && rows.contains{NWJapaneseStudyText.containsJapanese($0.text)}))else{return rows}
        var result=rows
        for y in [0.0,0.46] {for x in [0.0,0.46] {
            let normalized=CGRect(x:x,y:y,width:0.54,height:0.54)
            let rect=CGRect(x:normalized.minX*Double(image.width),y:normalized.minY*Double(image.height),width:normalized.width*Double(image.width),height:normalized.height*Double(image.height)).integral
            guard let crop=image.cropping(to:rect)else{continue}
            let local=sampledRows(crop,scale:2)
            let a=mappedRows(local.filter{interiorWindowRow($0,rect:rect,image:image)},rect:rect,image:image)
            func missing(_ candidate:NWOCRLine)->Bool {
                candidate.text.filter{NWJapaneseStudyText.component(String($0))}.count>=2 &&
                    !result.contains{NWJapaneseStudyText.containsJapanese($0.text) && area($0.bounds.intersection(candidate.bounds))/min(area($0.bounds),area(candidate.bounds))>0.2}
            }
            func extensionCandidate(_ candidate:NWOCRLine)->Bool {
                guard candidateOnly else{return false}
                let matches=rows.filter{NWJapaneseStudyText.containsJapanese($0.text) && sameRow($0.bounds,candidate.bounds) && area($0.bounds.intersection(candidate.bounds))/max(1e-12,area($0.bounds))>0.65}
                guard !matches.isEmpty,matches.allSatisfy({candidate.text.contains($0.text)})else{return false}
                let covered=matches.map(\.bounds).reduce(CGRect.null){$0.union($1)}
                return !covered.isNull && covered.width<candidate.bounds.width*0.7
            }
            func potential(_ candidate:NWOCRLine)->Bool {missing(candidate)||extensionCandidate(candidate)}
            guard a.contains(where:potential)else{continue}
            let detected=windowTextBoxes(crop)
            var contrast:[NWOCRLine]?
            func complete(_ candidate:NWOCRLine)->Bool {
                guard interiorWindowRow(candidate,rect:rect,image:image)else{return false}
                let b=candidate.bounds,h=b.height,aspect=Double(crop.height)/Double(crop.width)
                if detected.contains(where:{d in
                    let intersection=b.intersection(d)
                    return sameRow(b,d) && area(intersection)/max(1e-12,area(b))>=0.75 &&
                        (b.minX-d.minX>h*aspect*0.35 || d.maxX-b.maxX>h*aspect*0.35)
                }){return false}
                if candidate.text.count==2 && candidate.text.unicodeScalars.allSatisfy({(0x3041...0x3096).contains($0.value)}) {
                    if candidateOnly{return true}
                    if contrast==nil {contrast=autoreleasepool {
                        guard let adjusted=contrasted(crop)else{return []}
                        return sampledRows(adjusted,scale:1.6)
                    }}
                    return (contrast ?? []).contains{compactText($0.text)==compactText(candidate.text) && sameRow($0.bounds,b) && $0.readingConfidence>=0.5}
                }
                return true
            }
            let first=mappedRows(local.filter(complete),rect:rect,image:image)
            guard first.contains(where:potential)else{continue}
            for candidate in first where potential(candidate) {onCandidate?(candidate)}
            let b=mappedRows(sampledRows(crop,scale:1.6).filter(complete),rect:rect,image:image)
            let c=mappedRows(sampledRows(crop,scale:2.4).filter(complete),rect:rect,image:image)
            result=confirmedMissingRows(result,first:first,second:b+c,localContext:true)
            result=confirmedMissingRows(result,first:c,second:first+b,localContext:true)
            if first.contains(where:{missing($0) && $0.readingConfidence<0.5}) {
                let corrected=mappedRows(sampledRows(crop,scale:1.6,correction:true),rect:rect,image:image)
                result=confirmedMissingRows(result,first:first,second:b+c,localContext:true,corrected:corrected)
            }
        }}
        return recoverSparseColumnRows(result,anchors:rows,image:image)
    }

    private static func interiorWindowRow(_ row:NWOCRLine,rect:CGRect,image:CGImage)->Bool {
        let b=row.bounds,vertical=b.height*2,horizontal=vertical*rect.height/rect.width
        let left=rect.minX<=0 ? 1/rect.width:horizontal,right=rect.maxX>=Double(image.width) ? 1/rect.width:horizontal
        let top=rect.minY<=0 ? 1/rect.height:vertical,bottom=rect.maxY>=Double(image.height) ? 1/rect.height:vertical
        return b.minX>=left && b.maxX<=1-right && b.minY>=top && b.maxY<=1-bottom
    }
    private static func windowTextBoxes(_ image:CGImage)->[CGRect] {
        autoreleasepool {
            guard let sample=scaled(image,by:2,interpolation:.high)else{return []}
            let request=VNDetectTextRectanglesRequest();request.reportCharacterBoxes=true
            guard (try? VNImageRequestHandler(cgImage:sample,options:[:]).perform([request])) != nil else{return []}
            return (request.results ?? []).filter{($0.characterBoxes?.count ?? 0)>=2}.map{let b=$0.boundingBox;return CGRect(x:b.minX,y:1-b.maxY,width:b.width,height:b.height)}
        }
    }

    private static func recoverSparseColumnRows(_ rows:[NWOCRLine],anchors:[NWOCRLine],image:CGImage)->[NWOCRLine] {
        let japanese=anchors.filter{NWJapaneseStudyText.containsJapanese($0.text)}
        guard !japanese.isEmpty,japanese.count<=6 else{return rows}
        var result=rows
        for anchor in japanese.filter({$0.readingConfidence<=0.31 && $0.bounds.width<=0.35 && $0.bounds.height<=0.12}).prefix(3) {
            let b=anchor.bounds,h=b.height*Double(image.height)
            let rect=CGRect(x:b.minX*Double(image.width),y:b.minY*Double(image.height),width:b.width*Double(image.width),height:h).insetBy(dx:-max(2,h*0.35),dy:-max(2,h*2.5)).integral.intersection(CGRect(x:0,y:0,width:image.width,height:image.height))
            guard rect.width<=400,rect.height<=200,let crop=image.cropping(to:rect)else{continue}
            func complete(_ row:NWOCRLine)->Bool {
                let b=row.bounds
                return b.minX*rect.width>1 && b.maxX*rect.width<rect.width-1 &&
                    b.minY*rect.height>1 && b.maxY*rect.height<rect.height-1
            }
            let raw=mappedRows(sampledRows(crop,scale:1).filter(complete),rect:rect,image:image)
            let alternate:[NWOCRLine]=autoreleasepool {
                guard let contrast=contrasted(crop)else{return []}
                return mappedRows(((try? observations(contrast,rank:nil)) ?? []).filter(complete),rect:rect,image:image)
            }
            let measuredRaw=Array(separatePhysicalRows(rows+raw).suffix(raw.count))
            let measuredAlternate=Array(separatePhysicalRows(rows+alternate).suffix(alternate.count))
            result=confirmedMissingRows(result,first:measuredAlternate,second:measuredRaw)
            result=confirmedMissingRows(result,first:measuredRaw,second:measuredAlternate)
        }
        return result
    }
    private static func contrasted(_ image:CGImage)->CGImage? {
        let w=image.width,h=image.height
        guard w>0,h>0,w*h<=80_000,
              let context=CGContext(data:nil,width:w,height:h,bitsPerComponent:8,bytesPerRow:w*4,space:CGColorSpaceCreateDeviceRGB(),bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue),
              let bytes=context.data?.assumingMemoryBound(to:UInt8.self)else{return nil}
        context.interpolationQuality = .high;context.draw(image,in:CGRect(x:0,y:0,width:w,height:h))
        for p in stride(from:0,to:w*h*4,by:4) {
            guard bytes[p+3]==255 else{return nil}
            for channel in 0..<3 {bytes[p+channel]=UInt8(max(0,min(255,(Double(bytes[p+channel])-128)*1.2+128)))}
        }
        return context.makeImage()
    }

    private static func sampledRows(_ image:CGImage,scale:Double,correction:Bool = false)->[NWOCRLine] {
        autoreleasepool {
            guard let sample=scaled(image,by:scale,interpolation:.high)else{return []}
            return (try? observations(sample,correction:correction,rank:nil)) ?? []
        }
    }
    private static func mappedRows(_ rows:[NWOCRLine],rect:CGRect,image:CGImage)->[NWOCRLine] {
        let sx=rect.width/Double(image.width),sy=rect.height/Double(image.height),ox=rect.minX/Double(image.width),oy=rect.minY/Double(image.height)
        func map(_ box:CGRect)->CGRect {CGRect(x:ox+box.minX*sx,y:oy+box.minY*sy,width:box.width*sx,height:box.height*sy)}
        return rows.map{line in NWOCRLine(text:line.text,bounds:map(line.bounds),recognized:nil,sourceText:line.rawText,sourceBox:{range in line.rawBox(range).flatMap{visibleRect(map($0))}},alternatives:line.alternatives,consensusAlternatives:line.consensusAlternatives,sourceConfidence:line.readingConfidence)}
    }

    static func verifiedIconReadings(_ rows:[NWOCRLine],image:CGImage)->[NWOCRLine] {
        var budget=4
        return rows.map{row in
            guard budget>0,let last=row.text.last,last.unicodeScalars.count==1,
                  last.unicodeScalars.allSatisfy({(0x30A1...0x30FA).contains($0.value)}),
                  let punctuation=row.text.dropLast().last,["。","！","？"].contains(punctuation),
                  row.text.filter({NWJapaneseStudyText.component(String($0))}).count>=4,
                  let index=row.text.indices.last,let geometry=row.geometry,
                  let box=geometry.rectangles(for:[NSRange(index..<row.text.endIndex,in:row.text)]).first ?? nil else{return row}
            budget-=1
            guard colouredDownTriangle(image,rect:box)else{return row}
            let replacement=String(row.text.dropLast())+"▼"
            guard row.replacingText(replacement).geometry?.sourceRange(for:NSRange(replacement.startIndex...,in:replacement)) != nil else{return row}
            var result=row.replacingText(replacement)
            func icons(_ values:[String])->[String] {values.compactMap{$0.count==row.text.count ? String($0.dropLast())+"▼":nil}}
            result.alternatives=icons(row.alternatives);result.consensusAlternatives=icons(row.consensusAlternatives)
            return result
        }
    }

    private static func colouredDownTriangle(_ image:CGImage,rect:CGRect)->Bool {
        let measured=CGRect(x:rect.minX*Double(image.width),y:rect.minY*Double(image.height),width:rect.width*Double(image.width),height:rect.height*Double(image.height)).integral.intersection(CGRect(x:0,y:0,width:image.width,height:image.height))
        guard measured.width>=8,measured.height>=12,measured.width<=128,measured.height<=128,
              let crop=image.cropping(to:measured)else{return false}
        let width=crop.width,height=crop.height
        var pixels=[UInt8](repeating:0,count:width*height*4)
        let rendered=pixels.withUnsafeMutableBytes{bytes->Bool in
            guard let context=CGContext(data:bytes.baseAddress,width:width,height:height,bitsPerComponent:8,bytesPerRow:width*4,space:CGColorSpaceCreateDeviceRGB(),bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue|CGBitmapInfo.byteOrder32Big.rawValue)else{return false}
            context.draw(crop,in:CGRect(x:0,y:0,width:width,height:height));return true
        }
        guard rendered else{return false}
        let border=(0..<(width*height)).filter{$0%width==0 || $0%width==width-1 || $0/width==0 || $0/width==height-1}
        let background=(0..<3).map{channel->Int in let values=border.map{Int(pixels[$0*4+channel])}.sorted();return values[values.count/2]}
        var mask=[UInt8](repeating:0,count:width*height)
        for i in mask.indices {
            let rgb=(0..<3).map{Int(pixels[i*4+$0])},distance=(0..<3).reduce(0){$0+(rgb[$1]-background[$1])*(rgb[$1]-background[$1])}
            if pixels[i*4+3]>=240,(rgb.max()! - rgb.min()!)>60,rgb.max()!>80,distance>4900 {mask[i]=1}
        }
        var largest:[Int]=[]
        for seed in mask.indices where mask[seed]==1 {
            var component=[seed],cursor=0;mask[seed]=0
            while cursor<component.count {
                let i=component[cursor],x=i%width,y=i/width;cursor+=1
                for (xx,yy)in [(x-1,y),(x+1,y),(x,y-1),(x,y+1)]where xx>=0 && xx<width && yy>=0 && yy<height {
                    let next=yy*width+xx
                    if mask[next]==1 {mask[next]=0;component.append(next)}
                }
            }
            if component.count>largest.count{largest=component}
        }
        guard largest.count>=18 else{return false}
        let left=largest.map{$0%width}.min()!,right=largest.map{$0%width}.max()!,top=largest.map{$0/width}.min()!,bottom=largest.map{$0/width}.max()!
        let w=Double(right-left+1),h=Double(bottom-top+1),occupancy=Double(largest.count)/(w*h)
        guard w>=6,h>=6,h<=Double(height)*0.75,w<=Double(width)*0.95,
              (0.65...1.6).contains(h/w),(0.35...0.72).contains(occupancy)else{return false}
        var widths:[Double]=[],centres:[Double]=[]
        for y in top...bottom {
            let xs=largest.filter{$0/width==y}.map{$0%width}
            guard let min=xs.min(),let max=xs.max()else{return false}
            widths.append(Double(max-min+1));centres.append(Double(max+min)/2)
        }
        let n=Double(widths.count),middle=(n-1)/2,mean=widths.reduce(0,+)/n
        var covariance=0.0,xx=0.0,yy=0.0
        for i in widths.indices {let x=Double(i)-middle,y=widths[i]-mean;covariance+=x*y;xx+=x*x;yy+=y*y}
        let quarter=max(1,widths.count/4),start=widths.prefix(quarter).reduce(0,+)/Double(quarter),end=widths.suffix(quarter).reduce(0,+)/Double(quarter)
        return covariance<0 && xx>0 && yy>0 && covariance*covariance/(xx*yy)>0.88 && end<start*0.4 && centres.max()! - centres.min()!<w*0.2
    }

    static func separatePhysicalRows(_ rows:[NWOCRLine])->[NWOCRLine] {
        rows.map{row in
            var top:CGFloat=0,bottom:CGFloat=1
            for other in rows {
                let height=min(row.bounds.height,other.bounds.height),maximum=max(row.bounds.height,other.bounds.height)
                let horizontal=min(row.bounds.maxX,other.bounds.maxX)-max(row.bounds.minX,other.bounds.minX)
                guard height>0,height/maximum>=0.65,horizontal>min(row.bounds.width,other.bounds.width)*0.25,
                      abs(row.bounds.midY-other.bounds.midY)>height*0.55 else{continue}
                let split=(row.bounds.midY+other.bounds.midY)/2
                if other.bounds.midY>row.bounds.midY{bottom=min(bottom,split)}else{top=max(top,split)}
            }
            let band=CGRect(x:0,y:top,width:1,height:max(0,bottom-top))
            guard let bounds=visibleRect(row.bounds.intersection(band)),bounds != row.bounds else{return row}
            var separated=row;separated.bounds=bounds;separated.sourceText=row.rawText
            separated.sourceBox={range in row.rawBox(range).flatMap{visibleRect($0.intersection(band))}}
            return separated
        }
    }

    private static func recoverTsuReadings(_ rows:[NWOCRLine],image:CGImage,rank:ReadingRanker?)->[NWOCRLine] {
        guard rows.contains(where:{needsTsuReview($0.text)})else{return rows}
        guard let second=try? observations(image,correction:true,rank:nil)else{return rows}
        let corrected=reconstruct(second)
        var result=confirmedTsuReadings(rows,with:corrected,rank:rank)
        var budget=3
        for index in result.indices where needsTsuReview(result[index].text) && result[index].alternatives.isEmpty {
            guard budget>0 else{break};budget-=1
            let row=result[index]
            let rect=CGRect(x:row.bounds.minX*Double(image.width),y:row.bounds.minY*Double(image.height),width:row.bounds.width*Double(image.width),height:row.bounds.height*Double(image.height)).insetBy(dx:-3,dy:-3).integral.intersection(CGRect(x:0,y:0,width:image.width,height:image.height))
            guard let crop=image.cropping(to:rect),crop.width>0,crop.height>0 else{continue}
            let scale=min(4,min(2048/Double(crop.width),96/Double(crop.height)))
            guard scale>=1.5 else{continue}
            var votes:[NWOCRLine]=[]
            for interpolation in [CGInterpolationQuality.none,.high] {
                guard let sampled=scaled(crop,by:scale,interpolation:interpolation),
                      let observations=try? observations(sampled,correction:true,rank:nil),
                      !observations.isEmpty,
                      observations.allSatisfy({($0.recognized?.confidence ?? 0)>=0.8}) else{continue}
                let sorted=observations.sorted{$0.bounds.minX<$1.bounds.minX}
                guard sorted.allSatisfy({sameRow($0.bounds,sorted[0].bounds)})else{continue}
                let text=sorted.map(\.text).joined()
                guard tsuVariant(row.text,text)else{continue}
                var candidate=row.replacingText(text)
                candidate.sourceText=row.rawText;candidate.sourceBox=row.rawBox
                candidate.recognized=sorted.first?.recognized;votes.append(candidate)
            }
            if votes.count==2,compactText(votes[0].text)==compactText(votes[1].text) {
                result[index]=confirmedTsuReadings([row],with:[votes[0]],rank:rank)[0]
            }
        }
        return result
    }

    static func needsTsuReview(_ text:String)->Bool {
        let glyphs=Array(text)
        guard glyphs.count>2,glyphs.count<=256 else{return false}
        return glyphs.indices.dropFirst().dropLast().contains { i in
            (glyphs[i]=="つ" || glyphs[i]=="ツ") &&
            NWJapaneseStudyText.component(String(glyphs[i-1])) &&
            NWJapaneseStudyText.component(String(glyphs[i+1]))
        }
    }

    static func confirmedTsuReadings(_ rows:[NWOCRLine],with corrected:[NWOCRLine],rank:ReadingRanker?=nil)->[NWOCRLine] {
        rows.map { original in
            guard needsTsuReview(original.text)else{return original}
            var result=original
            for alternative in corrected {
                let overlap=original.bounds.intersection(alternative.bounds)
                guard sameRow(original.bounds,alternative.bounds),!overlap.isNull,
                      area(overlap)/max(area(original.bounds),area(alternative.bounds))>=0.75,
                      (alternative.readingConfidence)>=(original.readingConfidence)-0.08,
                      tsuVariant(original.text,alternative.text)else{continue}
                result.alternatives=Array(Set(result.alternatives+[alternative.text])).sorted().prefix(8).map{$0}
                let readings=[Reading(text:result.text,confidence:original.readingConfidence),
                              Reading(text:alternative.text,confidence:alternative.readingConfidence)]
                if preferredReading(readings,rank:rank)==1 {result.text=alternative.text}
            }
            return result
        }
    }

    private static func recoverConsensusReadings(_ rows:[NWOCRLine],image:CGImage,rank:ReadingRanker?,wholeWord:((String)->Bool)?)->[NWOCRLine] {
        var result=rows,budget=3,nativeBudget=2
        var correctedFrame:[NWOCRLine]?
        for index in rows.indices {
            let row=rows[index]
            guard row.readingConfidence<0.6,NWJapaneseStudyText.containsJapanese(row.text),row.text.count<=256,
                  wholeWord?(compactText(row.text)) != true else{continue}
            guard budget>0 else{break};budget-=1
            let rect=CGRect(x:row.bounds.minX*Double(image.width),y:row.bounds.minY*Double(image.height),width:row.bounds.width*Double(image.width),height:row.bounds.height*Double(image.height)).insetBy(dx:-3,dy:-3).integral.intersection(CGRect(x:0,y:0,width:image.width,height:image.height))
            guard let crop=image.cropping(to:rect)else{continue}
            let scale=min(4,min(2048/Double(crop.width),96/Double(crop.height)))
            var votes:[Reading]=[]
            if scale>=1.5 {
                for interpolation in [CGInterpolationQuality.none,.high] {
                    guard let sampled=scaled(crop,by:scale,interpolation:interpolation),let reading=try? cropReading(sampled,correction:true)else{continue}
                    votes.append(reading)
                }
            }
            if votes.count==2 {result[index]=confirmedConsensus(row,first:votes[0],second:votes[1],rank:rank)}
            if result[index].consensusAlternatives.isEmpty,nativeBudget>0 {
                nativeBudget-=1
                if let corrected=try? cropReading(crop,correction:true) {
                    for vote in votes {
                        result[index]=confirmedConsensus(result[index],first:corrected,second:vote,rank:rank)
                        if !result[index].consensusAlternatives.isEmpty{break}
                    }
                    if result[index].consensusAlternatives.isEmpty,let native=try? cropReading(crop,correction:false) {
                        result[index]=confirmedConsensus(result[index],first:corrected,second:native,rank:rank)
                    }
                    if result[index].consensusAlternatives.isEmpty {
                        if correctedFrame==nil {correctedFrame=(try? observations(image,correction:true,rank:nil,minimumHeight:nil)) ?? []}
                        for alternative in correctedFrame ?? [] {
                            let overlap=row.bounds.intersection(alternative.bounds)
                            guard sameRow(row.bounds,alternative.bounds),!overlap.isNull,
                                  area(overlap)/max(area(row.bounds),area(alternative.bounds))>=0.75 else{continue}
                            result[index]=confirmedConsensus(result[index],first:corrected,second:Reading(text:alternative.text,confidence:alternative.readingConfidence),rank:rank)
                            if !result[index].consensusAlternatives.isEmpty{break}
                        }
                    }
                }
            }
        }
        return result
    }

    private static func cropReading(_ image:CGImage,correction:Bool)throws->Reading? {
        let lines=try observations(image,correction:correction,rank:nil).sorted{$0.bounds.minX<$1.bounds.minX}
        guard let first=lines.first,lines.allSatisfy({sameRow($0.bounds,first.bounds)})else{return nil}
        return Reading(text:lines.map(\.text).joined(),confidence:lines.map(\.readingConfidence).min() ?? 0)
    }

    static func confirmedConsensus(_ original:NWOCRLine,first:Reading,second:Reading,rank:ReadingRanker?=nil)->NWOCRLine {
        guard original.readingConfidence<0.6,first.confidence>=max(0.5,original.readingConfidence+0.15),
              second.confidence>=max(0.5,original.readingConfidence+0.15)else{return original}
        let source=Array(original.text)
        guard source.count<=256 else{return original}
        func body(_ glyphs:[Character])->[Int]? {
            let indices=glyphs.indices.filter{NWJapaneseStudyText.component(String(glyphs[$0]))}
            guard let begin=indices.first,let end=indices.last,end-begin+1==indices.count,
                  glyphs[..<begin].filter({$0.isASCII && $0.isLetter}).count>=2,
                  glyphs.suffix(from:end+1).allSatisfy({!$0.isLetter && !$0.isNumber})else{return nil}
            return indices
        }
        let firstGlyphs=Array(first.text),secondGlyphs=Array(second.text)
        let positions:[Int],a:[Character],b:[Character],c:[Character]
        if let originalBody=body(source),let firstBody=body(firstGlyphs),let secondBody=body(secondGlyphs),originalBody.count==firstBody.count,originalBody.count==secondBody.count {
            positions=originalBody;a=positions.map{source[$0]};b=firstBody.map{firstGlyphs[$0]};c=secondBody.map{secondGlyphs[$0]}
        }else{
            positions=source.indices.filter{!source[$0].isWhitespace};a=positions.map{source[$0]};b=firstGlyphs.filter{!$0.isWhitespace};c=secondGlyphs.filter{!$0.isWhitespace}
        }
        guard a.count==b.count,a.count==c.count,a.count<=256 else{return original}
        var text=source,changes=0
        for i in a.indices where b[i]==c[i] && b[i] != a[i] {
            guard NWJapaneseStudyText.component(String(a[i])),NWJapaneseStudyText.component(String(b[i])),
                  NWJapaneseStudyText.preservesWritingSystems(String(a[i]),String(b[i]))else{continue}
            text[positions[i]]=b[i];changes+=1
        }
        guard (1...2).contains(changes)else{return original}
        let proposed=original.replacingText(String(text))
        guard proposed.geometry?.sourceRange(for:NSRange(proposed.text.startIndex...,in:proposed.text)) != nil else{return original}
        var result=original
        result.consensusAlternatives=Array(Set(original.consensusAlternatives+[proposed.text])).sorted().prefix(4).map{$0}
        if let rank,rank(proposed.text)>rank(original.text)+0.6 {
            result.text=proposed.text
            result.alternatives=original.alternatives.filter{tsuVariant(result.text,$0)}
        }
        return result
    }

    static func consensusVariant(_ source:String,_ candidate:String)->Bool {
        let a=Array(source),b=Array(candidate)
        guard a.count==b.count,a.count<=256 else{return false}
        let changed=a.indices.filter{a[$0] != b[$0]}
        return (1...2).contains(changed.count) && changed.allSatisfy {
            NWJapaneseStudyText.component(String(a[$0])) && NWJapaneseStudyText.component(String(b[$0])) &&
            NWJapaneseStudyText.preservesWritingSystems(String(a[$0]),String(b[$0]))
        }
    }

    static func resolvedReadings(_ row:NWOCRLine,rank:@escaping ReadingRanker)->NWOCRLine {
        let choices=([row.text]+row.alternatives).map{Reading(text:$0,confidence:1)}
        var result=row.replacingText(choices[preferredReading(choices,rank:rank)].text)
        for candidate in row.consensusAlternatives where consensusVariant(row.text,candidate) {
            if rank(candidate)>rank(result.text)+0.6 {result.text=candidate}
        }
        return result
    }

    private static func observations(_ image: CGImage, correction: Bool = false, rank: ReadingRanker?,minimumHeight:Float? = 0.008) throws -> [NWOCRLine] {
        let request = VNRecognizeTextRequest()
        request.recognitionLevel = .accurate
        request.recognitionLanguages = ["ja-JP", "en-US"]
        request.usesLanguageCorrection = correction
        if let minimumHeight {request.minimumTextHeight=minimumHeight}
        try VNImageRequestHandler(cgImage: image, options: [:]).perform([request])
        return (request.results ?? []).compactMap { observation in
            let candidates = observation.topCandidates(4)
            guard !candidates.isEmpty else { return nil }
            let readings = candidates.map { Reading(text: $0.string, confidence: $0.confidence) }
            let candidate = candidates[preferredReading(readings, rank: rank)]
            let b = observation.boundingBox
            guard let visible=visibleRect(CGRect(x:b.minX,y:1-b.maxY,width:b.width,height:b.height))else{return nil}
            return NWOCRLine(text: candidate.string,
                bounds: visible, recognized: candidate,
                alternatives: candidates.filter { $0.confidence >= candidate.confidence-0.08 && tsuVariant(candidate.string,$0.string) }.map(\.string),
                consensusAlternatives: candidate.confidence<0.6 ? candidates.filter{$0.confidence>=candidate.confidence-0.08 && voicingVariant(candidate.string,$0.string)}.map(\.string):[])
        }
    }

    private static func scaled(_ image: CGImage, by scale: Double, interpolation: CGInterpolationQuality) -> CGImage? {
        let width = Int(Double(image.width)*scale), height = Int(Double(image.height)*scale)
        guard width > 0, height > 0, width*height <= 8_000_000,
              let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                  bytesPerRow: width*4, space: CGColorSpaceCreateDeviceRGB(),
                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        context.interpolationQuality = interpolation
        context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        return context.makeImage()
    }

    static func preferredReading(_ readings: [Reading], rank: ReadingRanker? = nil) -> Int {
        guard let first = readings.first, let rank else { return 0 }
        var best = 0
        var scores: [Int: Double] = [:]
        for index in readings.indices.dropFirst() {
            let alternate = readings[index]
            guard alternate.confidence >= first.confidence-0.08,
                  tsuVariant(first.text, alternate.text) ||
                    (first.confidence<0.6 && voicingVariant(first.text,alternate.text)) else { continue }
            let current = scores[best] ?? rank(readings[best].text)
            scores[best] = current
            let score = rank(alternate.text)
            scores[index] = score
            if score > current+0.6 { best = index }
        }
        return best
    }

    static func voicingVariant(_ source:String,_ candidate:String)->Bool {
        let a=Array(source),b=Array(candidate)
        guard a.count==b.count,a.count<=256 else{return false}
        let changes=a.indices.filter{a[$0] != b[$0]}
        func base(_ glyph:Character)->String {
            String(String.UnicodeScalarView(String(glyph).decomposedStringWithCanonicalMapping.unicodeScalars.filter{$0.value != 0x3099 && $0.value != 0x309A}))
        }
        return (1...2).contains(changes.count) && changes.allSatisfy {
            let left=base(a[$0]),right=base(b[$0])
            return NWJapaneseStudyText.component(String(a[$0])) && NWJapaneseStudyText.component(String(b[$0])) &&
                left==right && (left != String(a[$0]) || right != String(b[$0]))
        }
    }

    static func tsuVariant(_ lhs: String, _ rhs: String) -> Bool {
        let a = Array(lhs), b = Array(rhs)
        guard a.count == b.count, a.count <= 256 else { return false }
        let changed=a.indices.filter{a[$0] != b[$0]}
        guard (1...2).contains(changed.count)else{return false}
        let tsu=changed.filter { i in
            i>0 && i+1<a.count && NWJapaneseStudyText.component(String(a[i-1])) &&
            NWJapaneseStudyText.component(String(a[i+1])) &&
            (Set([a[i],b[i]])==Set("っつ") || Set([a[i],b[i]])==Set("ッツ"))
        }
        if tsu.count==changed.count{return true}
        guard changed.count==2,tsu.count==1,let i=tsu.first,
              a[i]=="つ",b[i]=="っ",changed.contains(i+1),
              ["た","て"].contains(b[i+1]),
              a[i-1].unicodeScalars.allSatisfy({(0x4E00...0x9FFF).contains($0.value)}),
              a[i+1].unicodeScalars.allSatisfy({(0x3041...0x3096).contains($0.value)})else{return false}
        return true
    }

    static func supplement(_ primary: [NWOCRLine], with secondary: [NWOCRLine], rank: ReadingRanker? = nil,wholeWord:((String)->Bool)? = nil) -> [NWOCRLine] {
        var result = primary
        for extra in secondary {
            let matches = result.indices.filter { i in
                let intersection = result[i].bounds.intersection(extra.bounds)
                let smaller = min(area(result[i].bounds), area(extra.bounds))
                return smaller > 0 && !intersection.isNull && area(intersection)/smaller > 0.5
            }
            if matches.isEmpty { result.append(extra); continue }
            let compact = compactText(extra.text)
            let knownBounds=matches.reduce(CGRect.null){$0.union(result[$1].bounds)}
            let glyphAdvance=matches.map{advance(result[$0])}.min() ?? 0
            if extra.bounds.width-knownBounds.width>=glyphAdvance*0.5,matches.allSatisfy({ i in
                sameRow(result[i].bounds, extra.bounds)
                    && compact.contains(compactText(result[i].text))
                    && compact.count > compactText(result[i].text).count
            }) {
                let removed = Set(matches)
                result = result.enumerated().filter { !removed.contains($0.offset) }.map(\.element)
                result.append(extra)
            } else if matches.count == 1, let i = matches.first,
                      betterMeasuredReading(extra,than:result[i],rank:rank,wholeWord:wholeWord) {
                result[i]=extra
            } else if matches.count == 1, let i = matches.first,
                      preferredReading([Reading(text: result[i].text, confidence: result[i].recognized?.confidence ?? 1),
                          Reading(text: extra.text, confidence: extra.recognized?.confidence ?? 0)], rank: rank) == 1 {
                result[i] = extra
            } else if matches.count == 1, let i = matches.first, tsuVariant(result[i].text,extra.text),
                      (extra.recognized?.confidence ?? 0) >= (result[i].recognized?.confidence ?? 1)-0.08 {
                result[i].alternatives = Array(Set(result[i].alternatives+[extra.text])).sorted().prefix(4).map { $0 }
            }
        }
        return result
    }

    private static func betterMeasuredReading(_ proposed:NWOCRLine,than original:NWOCRLine,rank:ReadingRanker?,wholeWord:((String)->Bool)?)->Bool {
        let confidence=original.readingConfidence,alternative=proposed.recognized?.confidence ?? 0
        let a=compactText(original.text),b=compactText(proposed.text)
        guard confidence<0.5,alternative>=confidence,a.count==b.count,!a.isEmpty,a.count<=256,
              NWJapaneseStudyText.containsJapanese(a),NWJapaneseStudyText.containsJapanese(b),
              NWJapaneseStudyText.preservesWritingSystems(a,b),
              original.replacingText(proposed.text).geometry?.sourceRange(for:NSRange(proposed.text.startIndex...,in:proposed.text)) != nil else{return false}
        if let rank {
            let strongerVision=alternative>=confidence+0.15
            let recoveredWord=wholeWord?(b)==true && wholeWord?(a)==false
            return (strongerVision || recoveredWord) && rank(proposed.text)>rank(original.text)+0.6
        }
        return !needsTsuReview(original.text) && alternative>=confidence+0.3
    }

    private static func area(_ b: CGRect) -> CGFloat { max(0,b.width)*max(0,b.height) }
    private static func compactText(_ text: String) -> String { String(text.filter { !$0.isWhitespace }) }
    private static func sameRow(_ a: CGRect, _ b: CGRect) -> Bool {
        let height = min(a.height,b.height)
        return height > 0 && height/max(a.height,b.height) >= 0.65
            && abs(a.midY-b.midY) <= height*0.35
    }
    private static func advance(_ line: NWOCRLine) -> CGFloat {
        line.bounds.width/CGFloat(max(1, compactText(line.text).count))
    }
    private static func japaneseBoundary(_ glyph: Character) -> Bool {
        NWJapaneseStudyText.component(String(glyph)) || "、。！？「」『』（）…・".contains(glyph)
    }

    static func normalizeSpacing(_ line: NWOCRLine) -> NWOCRLine {
        let source = line.rawText
        let characters = Array(source.indices)
        var result = "", i = 0
        while i < characters.count {
            let start = i
            guard source[characters[i]].isWhitespace else {
                result.append(source[characters[i]]); i += 1; continue
            }
            while i < characters.count, source[characters[i]].isWhitespace { i += 1 }
            let end = i < characters.count ? characters[i] : source.endIndex
            let whitespace = source[characters[start]..<end]
            var remove = false
            if start > 0, i < characters.count, !whitespace.contains(where: \.isNewline),
               NWJapaneseStudyText.component(String(source[characters[start-1]])),
               NWJapaneseStudyText.component(String(source[characters[i]])) {
                let leftRange = NSRange(characters[start-1]..<characters[start], in: source)
                let rightRange = NSRange(characters[i]..<source.index(after: characters[i]), in: source)
                if let left = line.rawBox(leftRange), let right = line.rawBox(rightRange),
                   sameRow(left,right), right.minX >= left.maxX-advance(line)*0.2,
                   right.minX-left.maxX <= advance(line)*1.1 {
                    remove = true
                }
            }
            if !remove { result += whitespace }
        }
        var normalized = line.replacingText(result)
        normalized.alternatives = line.alternatives.map { alternative in
            var source = line
            source.sourceText = alternative; source.text = alternative; source.alternatives = []
            return normalizeSpacing(source).text
        }.filter { tsuVariant(result,$0) }
        return normalized
    }

    static func reconstruct(_ input: [NWOCRLine]) -> [NWOCRLine] {
        var rows: [[NWOCRLine]] = []
        for line in input.map(normalizeSpacing).sorted(by: { $0.bounds.midY < $1.bounds.midY }) {
            if let row = rows.indices.min(by: {
                abs(rows[$0][0].bounds.midY-line.bounds.midY) < abs(rows[$1][0].bounds.midY-line.bounds.midY)
            }), sameRow(rows[row][0].bounds,line.bounds) { rows[row].append(line) }
            else { rows.append([line]) }
        }
        return rows.flatMap { row -> [NWOCRLine] in
            var groups: [[NWOCRLine]] = []
            for line in row.sorted(by: { $0.bounds.minX < $1.bounds.minX }) {
                if let last = groups.last?.last,
                   let end = last.text.last, let start = line.text.first,
                   japaneseBoundary(end), japaneseBoundary(start),
                   line.bounds.minX-last.bounds.maxX >= -min(advance(last),advance(line))*0.2,
                   line.bounds.minX-last.bounds.maxX <= min(advance(last),advance(line))*1.25 {
                    groups[groups.count-1].append(line)
                } else { groups.append([line]) }
            }
            return groups.map(join)
        }
    }

    private static func join(_ pieces: [NWOCRLine]) -> NWOCRLine {
        guard pieces.count > 1 else { return pieces[0] }
        var source = "", spans: [(line: NWOCRLine, range: NSRange)] = []
        for piece in pieces {
            if !source.isEmpty { source += " " }
            let range = NSRange(location: (source as NSString).length, length: (piece.rawText as NSString).length)
            source += piece.rawText; spans.append((piece,range))
        }
        var alternatives: [String] = [],consensus:[String]=[]
        for index in pieces.indices {
            for alternative in pieces[index].alternatives {
                alternatives.append(pieces.enumerated().map { $0.offset == index ? alternative : $0.element.text }.joined())
            }
            for alternative in pieces[index].consensusAlternatives {
                consensus.append(pieces.enumerated().map{$0.offset==index ? alternative:$0.element.text}.joined())
            }
        }
        return NWOCRLine(text: pieces.map(\.text).joined(), bounds: pieces.reduce(CGRect.null) { $0.union($1.bounds) },
            recognized: nil, sourceText: source, sourceBox: { range in
                var box = CGRect.null
                for span in spans {
                    let part = NSIntersectionRange(range,span.range)
                    guard part.length > 0 else { continue }
                    let local = NSRange(location: part.location-span.range.location, length: part.length)
                    guard let measured = span.line.rawBox(local) else { return nil }
                    box = box.union(measured)
                }
                return box.isNull ? nil : box
            }, alternatives: Array(alternatives.prefix(8)), consensusAlternatives:Array(consensus.prefix(4)), sourceConfidence: pieces.map(\.readingConfidence).min())
    }
}
