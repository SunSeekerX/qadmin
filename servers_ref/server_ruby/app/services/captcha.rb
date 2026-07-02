require 'securerandom'

# 数学验证码：生成 SVG + 答案，前端内联渲染。答案大小写不敏感比对
# 对齐 PHP Captcha::math（基础版）
class Captcha
  # 返回 [svg 字符串, 答案文本]
  def self.math
    a = rand(1..9)
    b = rand(1..9)
    answer = (a + b).to_s
    text = "#{a} + #{b} = ?"
    svg = '<svg xmlns="http://www.w3.org/2000/svg" width="115" height="38" viewBox="0 0 115 38">' \
          '<rect width="115" height="38" fill="#f0f2f5"/>' \
          "<text x=\"12\" y=\"26\" font-size=\"22\" font-family=\"Arial,Helvetica,sans-serif\" fill=\"#333\">#{text}</text>" \
          '</svg>'
    [svg, answer]
  end
end
