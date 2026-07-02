// 算术验证码（对齐 NestJS svgCaptcha.createMathExpr / C# CaptchaService）
// 图片是 SVG，Redis 存答案文本，EX 300

#pragma once

#include <json/json.h>

#include <random>
#include <string>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

#include <drogon/drogon.h>

class CaptchaService {
 public:
  // 生成验证码：返回 { img, uuid }；答案存 qadmin:captcha:{uuid} EX300
  Json::Value create() {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> d(1, 9);
    int a = d(gen), b = d(gen);
    std::string answer = std::to_string(a + b);
    std::string uuid = drogon::utils::getUuid();
    std::string text = std::to_string(a) + " + " + std::to_string(b) + " = ?";

    RedisUtil::setEx(RedisKeys::captcha(uuid), answer, RedisKeys::kCaptchaTtl);

    Json::Value result(Json::objectValue);
    result["img"] = renderSvg(text);
    result["uuid"] = uuid;
    return result;
  }

 private:
  std::string renderSvg(const std::string& text) {
    std::string svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='115' height='38' viewBox='0,0,115,38'>"
        "<rect width='115' height='38' fill='#f0f2f5'/>"
        "<text x='12' y='26' font-size='22' font-family='Arial' fill='#333'>" +
        text + "</text></svg>";
    return svg;
  }
};
