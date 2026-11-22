import Foundation

enum FrontendPerformanceMath {
    static func signature(_ config:[String:Any])->String {
        let settings=config["alerts"] as! [String:Any], thresholds=settings["thresholds"] as! [String:Any],projects=config["projects"] as! [[String:Any]]
        let integer:(String)->String={String((settings[$0] as! NSNumber).intValue)}
        return [String(settings["enabled"] as! Bool),integer("windowMinutes"),integer("minSamples"),integer("consecutiveWindows"),thresholds.keys.sorted().map{"\($0)=\(canonicalNumber(Double((thresholds[$0] as! NSNumber).stringValue)!))"}.joined(separator:","),projects.filter{$0["enabled"] as? Bool == true}.map{$0["id"] as! String}.sorted().joined(separator:",")].joined(separator:";")
    }
    // Shared signatures need shortest-roundtrip decimal text, independent of system locale.
    static func canonicalNumber(_ value:Double)->String {
        let parts=String(value).lowercased().split(separator:"e").map(String.init)
        let exponent=parts.count==2 ? Int(parts[1])! : 0
        let mantissa=parts[0],decimal=mantissa.firstIndex(of:".").map{mantissa.distance(from:mantissa.startIndex,to:$0)} ?? mantissa.count
        let digits=mantissa.replacingOccurrences(of:".",with:""),position=decimal+exponent
        var output:String
        if position<=0{output="0."+String(repeating:"0",count:-position)+digits}
        else if position>=digits.count{output=digits+String(repeating:"0",count:position-digits.count)}
        else{let split=digits.index(digits.startIndex,offsetBy:position);output=String(digits[..<split])+"."+String(digits[split...])}
        if output.contains("."){while output.hasSuffix("0"){output.removeLast()};if output.hasSuffix("."){output.removeLast()}}
        return output
    }
    static func quantile(_ bins:[(Double,Double)],_ fraction:Double,_ maximum:Double,_ metric:String)->Double {
        let target=ceil(bins.reduce(0){$0+$1.1}*fraction);var cumulative=0.0
        for (bin,count) in bins.sorted(by:{$0.0<$1.0}) { cumulative+=count;if cumulative>=target {return min(maximum,bin==0 ? 0 : (pow(1.01,bin)-1)/(metric=="CLS" ? 1000 : 1))} };return 0
    }
}
