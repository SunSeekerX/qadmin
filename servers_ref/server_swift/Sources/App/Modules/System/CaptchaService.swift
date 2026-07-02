import Foundation

// 算术验证码（对齐 NestJS svgCaptcha.createMathExpr / C# CaptchaService）：图片是 SVG，Redis 存答案文本。
enum CaptchaService {
    // 生成 (svg, uuid, answer)
    static func create() -> (svg: String, uuid: String, answer: String) {
        let a = Int.random(in: 1...9)
        let b = Int.random(in: 1...9)
        let answer = String(a + b)
        let uuid = UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
        let svg = renderSvg("\(a) + \(b) = ?")
        return (svg, uuid, answer)
    }

    private static func renderSvg(_ text: String) -> String {
        var sb = "<svg xmlns='http://www.w3.org/2000/svg' width='115' height='38' viewBox='0,0,115,38'>"
        sb += "<rect width='115' height='38' fill='#f0f2f5'/>"
        let escaped = text.replacingOccurrences(of: "<", with: "&lt;").replacingOccurrences(of: ">", with: "&gt;")
        sb += "<text x='12' y='26' font-size='22' font-family='Arial' fill='#333'>\(escaped)</text>"
        for _ in 0..<3 {
            let x1 = Int.random(in: 0..<115), y1 = Int.random(in: 0..<38)
            let x2 = Int.random(in: 0..<115), y2 = Int.random(in: 0..<38)
            let color = String(format: "%06x", Int.random(in: 0x100000...0xFFFFFF))
            sb += "<line x1='\(x1)' y1='\(y1)' x2='\(x2)' y2='\(y2)' stroke='#\(color)' stroke-width='1'/>"
        }
        sb += "</svg>"
        return sb
    }
}
