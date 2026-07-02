<?php

namespace app\modules\login;

// 数学验证码：生成 SVG + 答案，前端内联渲染 SVG。答案大小写不敏感比对
class Captcha
{
    // 返回 [svg 字符串, 答案]
    public static function math(): array
    {
        $a = random_int(1, 9);
        $b = random_int(1, 9);
        $answer = (string) ($a + $b);
        $text = "{$a} + {$b} = ?";
        $svg = '<svg xmlns="http://www.w3.org/2000/svg" width="115" height="38" viewBox="0 0 115 38">'
            . '<rect width="115" height="38" fill="#f0f2f5"/>'
            . '<text x="12" y="26" font-size="22" font-family="Arial,Helvetica,sans-serif" fill="#333">' . $text . '</text>'
            . '</svg>';
        return [$svg, $answer];
    }
}
