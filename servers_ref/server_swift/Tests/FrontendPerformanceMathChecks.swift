import Foundation

@main struct FrontendPerformanceMathChecks {
    static func main() {
        let cases:[(Double,String)]=[(200,"200"),(0.1234567890123456,"0.1234567890123456"),(0.000001,"0.000001"),(86400000,"86400000"),(0.1,"0.1")]
        for (value,expected) in cases {precondition(FrontendPerformanceMath.canonicalNumber(value)==expected)}
        let bucket:(Double)->Double={1+floor(log(1+$0)/log(1.01))}
        let p=FrontendPerformanceMath.quantile([(bucket(100),99),(bucket(10000),1)],0.95,10000,"INP")
        precondition(p>=100 && p<=101.01)
        precondition(FrontendPerformanceMath.quantile([(0,20)],0.75,0,"CLS")==0)
        let values=["CLS":0.1234567890123456,"INP":200.0]
        let signature="true;15;20;2;"+values.keys.sorted().map{"\($0)=\(FrontendPerformanceMath.canonicalNumber(values[$0]!))"}.joined(separator:",")+";qadmin"
        precondition(signature=="true;15;20;2;CLS=0.1234567890123456,INP=200;qadmin")
        let now=Date().timeIntervalSince1970*1000
        let event:[String:Any]=["id":"fixture","occurredAt":floor(now),"updatedAt":floor(now),"metric":"INP","value":100,"sampleClass":"baseline","sampleRate":0.1,"route":"/test","device":"desktop","browser":"Chrome"]
        let batch:[String:Any]=["project":"qadmin","app":"admin","environment":"production","release":"v1","sessionId":"session-1","events":[event]]
        precondition((try! FrontendPerformanceRules.batch(batch))["events"] != nil)
        for (key,value) in [("value",true as Any),("value","100" as Any),("sampleRate",0 as Any),("sampleClass",["baseline"] as Any),("device",["desktop"] as Any),("route","/test?secret=x" as Any),("pageSize",1001 as Any),("updatedAt",now+120000 as Any)] {
            var row=event;row[key]=value;var invalid=batch;invalid["events"]=[row]
            precondition((try? FrontendPerformanceRules.batch(invalid))==nil)
        }
        let config=FrontendPerformanceRules.defaultConfig()
        precondition(FrontendPerformanceRules.originAllowed(config,project:"qadmin",supplied:"https://example.test:443",own:"https://example.test"))
        precondition(!FrontendPerformanceRules.originAllowed(config,project:"qadmin",supplied:"https://bad.test",own:"https://example.test"))
        precondition((try! FrontendPerformanceRules.query(["limit":"1000","pageSize":"500"]))["limit"]=="1000")
        precondition((try? FrontendPerformanceRules.query(["limit":"1001"]))==nil)
        let fixturePath=CommandLine.arguments.dropFirst().first ?? "../../tests/fixtures/frontend_observability/canonical_numbers.json"
        let fixture=try! JSONSerialization.jsonObject(with:Data(contentsOf:URL(fileURLWithPath:fixturePath))) as! [String:Any]
        for row in fixture["cases"] as! [[String:Any]]{let actual=FrontendPerformanceMath.canonicalNumber(try! FrontendPerformanceRules.number(row["input"],0.000001,86400000));precondition(actual==row["canonical"] as! String,"\(row["name"]!): actual=\(actual) expected=\(row["canonical"]!)")}
        let shared=fixture["signatureCase"] as! [String:Any]
        precondition(FrontendPerformanceMath.signature(shared["config"] as! [String:Any])==shared["expectedSignature"] as! String)
        let normalized=try! FrontendPerformanceRules.config(shared["config"] as! [String:Any])
        let serialized=String(decoding:try! JSONSerialization.data(withJSONObject:normalized),as:UTF8.self)
        for key in ["windowMinutes","minSamples","consecutiveWindows"]{precondition(serialized.range(of:"\"\(key)\":[0-9]+[.]",options:.regularExpression)==nil)}
        print("31 Swift native validation/histogram/shared-signature checks passed")
    }
}
