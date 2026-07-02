package com.qadmin.modules.login

import java.security.SecureRandom

// 算术 SVG 验证码（对齐 NestJS svgCaptcha.createMathExpr：题面为算术表达式，答案为计算结果）。
// 自己拼 <svg>，含随机表达式文本与干扰线；答案存 Redis，登录时大小写不敏感比对。
object CaptchaHelper {
    private val random = SecureRandom()

    data class Captcha(val svg: String, val answer: String)

    // 生成一道加/减/乘算术题，返回题面 SVG 与答案字符串
    fun create(): Captcha {
        val (text, answer) = randomExpr()
        return Captcha(renderSvg(text), answer.toString())
    }

    // 随机算术表达式，保证结果非负
    private fun randomExpr(): Pair<String, Int> {
        return when (random.nextInt(3)) {
            0 -> {
                val a = random.nextInt(90) + 10
                val b = random.nextInt(90) + 10
                "$a + $b = ?" to (a + b)
            }
            1 -> {
                val a = random.nextInt(90) + 10
                val b = random.nextInt(a) + 1
                "$a - $b = ?" to (a - b)
            }
            else -> {
                val a = random.nextInt(8) + 2
                val b = random.nextInt(8) + 2
                "$a × $b = ?" to (a * b)
            }
        }
    }

    private val colors = listOf("#1f77b4", "#d62728", "#2ca02c", "#9467bd", "#ff7f0e", "#17becf")

    // 渲染题面到 SVG，逐字符随机颜色/位移/旋转 + 干扰线
    private fun renderSvg(text: String): String {
        val width = 130
        val height = 40
        val sb = StringBuilder()
        sb.append("""<svg xmlns="http://www.w3.org/2000/svg" width="$width" height="$height" viewBox="0 0 $width $height">""")
        sb.append("""<rect width="$width" height="$height" fill="#f7f7f7"/>""")
        var x = 8
        for (ch in text) {
            if (ch == ' ') {
                x += 6
                continue
            }
            val y = 28 + random.nextInt(8) - 4
            val rotation = random.nextInt(30) - 15
            val color = colors[random.nextInt(colors.size)]
            val safe = escape(ch)
            sb.append(
                """<text x="$x" y="$y" font-size="22" font-family="monospace" fill="$color" transform="rotate($rotation $x $y)">$safe</text>""",
            )
            x += 14
        }
        // 干扰线
        repeat(3) {
            sb.append(
                """<line x1="${random.nextInt(width)}" y1="${random.nextInt(height)}" x2="${random.nextInt(width)}" y2="${random.nextInt(height)}" stroke="${colors[random.nextInt(colors.size)]}" stroke-width="1" opacity="0.5"/>""",
            )
        }
        sb.append("</svg>")
        return sb.toString()
    }

    private fun escape(ch: Char): String = when (ch) {
        '<' -> "&lt;"
        '>' -> "&gt;"
        '&' -> "&amp;"
        else -> ch.toString()
    }
}
