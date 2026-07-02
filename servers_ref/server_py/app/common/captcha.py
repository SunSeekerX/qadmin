# SVG 数学表达式验证码：对齐 NestJS svg-captcha.createMathExpr（自实现，无新依赖）
# 返回 (svg字符串, 答案文本)，答案存 Redis，校验时小写比对
import random

_W, _H = 116, 38


def create_math_captcha() -> tuple[str, str]:
    a = random.randint(1, 9)
    b = random.randint(1, 9)
    if random.random() < 0.5:
        text = f"{a} + {b} = ?"
        answer = str(a + b)
    else:
        if a < b:
            a, b = b, a
        text = f"{a} - {b} = ?"
        answer = str(a - b)
    return _render_svg(text), answer


def _rand_color() -> str:
    return f"rgb({random.randint(0, 150)},{random.randint(0, 150)},{random.randint(0, 150)})"


def _render_svg(text: str) -> str:
    # 干扰线
    lines = []
    for _ in range(3):
        x1, y1 = random.randint(0, _W), random.randint(0, _H)
        x2, y2 = random.randint(0, _W), random.randint(0, _H)
        lines.append(
            f'<path d="M{x1} {y1} L{x2} {y2}" stroke="{_rand_color()}" fill="none"/>'
        )
    chars = []
    x = 8
    for ch in text:
        if ch != " ":
            dy = random.randint(-3, 3)
            chars.append(
                f'<text x="{x}" y="{26 + dy}" font-size="22" font-family="monospace" '
                f'fill="{_rand_color()}">{ch}</text>'
            )
        x += 13
    body = "".join(lines) + "".join(chars)
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{_W}" height="{_H}" '
        f'viewBox="0 0 {_W} {_H}">{body}</svg>'
    )
