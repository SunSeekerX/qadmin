import Foundation

// 业务时区日期范围 → UTC 边界（对齐 NestJS bizDateRangeWhere / C# TimeUtil.ParseBizTimeToUtc）。
// DB 存 UTC；前端提交业务时区日期/时刻，这里转成 UTC 后用于 create_time 范围过滤。
// 纯日期(YYYY-MM-DD)：begin 当日 00:00:00、end 当日 23:59:59（右闭，整天）；带时分秒则精确。
enum BizTime {
    private static var bizTz: TimeZone { TimeZone(identifier: Env.shared.bizTimezone) ?? TimeZone(identifier: "UTC")! }

    // 业务时区起始边界 → UTC "yyyy-MM-dd HH:mm:ss"；非法返回 nil
    static func beginToUtc(_ raw: String) -> String? {
        let trimmed = raw.trimmingCharacters(in: .whitespaces)
        if trimmed.isEmpty { return nil }
        let full = trimmed.count <= 10 ? trimmed + " 00:00:00" : trimmed
        return convert(full)
    }

    // 业务时区结束边界 → UTC "yyyy-MM-dd HH:mm:ss"（纯日期补 23:59:59，右闭）；非法返回 nil
    static func endToUtc(_ raw: String) -> String? {
        let trimmed = raw.trimmingCharacters(in: .whitespaces)
        if trimmed.isEmpty { return nil }
        let full = trimmed.count <= 10 ? trimmed + " 23:59:59" : trimmed
        return convert(full)
    }

    private static func convert(_ bizDateTime: String) -> String? {
        let inFmt = DateFormatter()
        inFmt.locale = Locale(identifier: "en_US_POSIX")
        inFmt.dateFormat = "yyyy-MM-dd HH:mm:ss"
        inFmt.timeZone = bizTz
        guard let date = inFmt.date(from: bizDateTime) else { return nil }
        let outFmt = DateFormatter()
        outFmt.locale = Locale(identifier: "en_US_POSIX")
        outFmt.dateFormat = "yyyy-MM-dd HH:mm:ss"
        outFmt.timeZone = TimeZone(identifier: "UTC")!
        return outFmt.string(from: date)
    }
}
