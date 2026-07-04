// 统一日志 sink：给 std::cout / std::cerr 装「行前缀」streambuf，把代码里已有的
// `[ctx] message` 输出改写成 [C++] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message
// （对齐 llysc/NestJS 与 server_go pkg/logger/nest_encoder.go、server_rust pretty_log.rs）。
// cout=INFO("  LOG")→stdout，cerr=ERROR→stderr（容器 entrypoint tee: stdout→app.log / stderr→err.log 并轮转）。
// sink 方案（与 JVM logback / Rust NestFormatter 同思路）：不改 400+ 处 std::cout/std::cerr 调用点，install() 一次即全局生效。
// 级别按「流」固定（cout→LOG / cerr→ERROR）适配绝大多数（cout 是进度、cerr 是 catch 诊断）；少数语义级别与流不符的
// 调用点（如明确的 DEBUG 日志）用下面的 writeLine(级别显式) 直接输出，绕过 sink（见 SmsSender 的 SMS-DEBUG）。
// 时间戳走业务时区（bizTzRef，默认 Asia/Shanghai，main() 在 Env 加载后 setBizTimezone 切到配置值）。
// Drogon/trantor 框架日志经 setOutputFunction 也纳入统一信封（见 writeFramework / main.cc）。
#ifndef QADMIN_NESTLOG_H
#define QADMIN_NESTLOG_H

#include <unistd.h>

#include <cstdio>
#include <ctime>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <string>

#include "common/TimeUtil.h"

namespace NestLog {

// 业务时区（仅日志时间戳用）：默认 Asia/Shanghai，main() 在 Env 加载后调 setBizTimezone 切到配置值。
// 刻意独立于 Env（不经 Env::get()）——使 sink 能在 Env::get() 之前安装，让 Env 自身的配置错误日志(std::cerr)
// 也走统一格式，且避免「Env 构造期打日志 → sink 取时间 → Env::get()」的再入。
// 生命周期：install() 后、Drogon 起线程前由 main() 单线程 setBizTimezone 一次，此后只读，无并发写。
inline std::string& bizTzRef() {
  static std::string tz = "Asia/Shanghai";
  return tz;
}
inline void setBizTimezone(const char* tz) {
  if (tz && *tz) bizTzRef() = tz;
}

// 整行写出的全局锁（writeLine 用；LineStreamBuf 用自己的私有锁）
inline std::mutex& frameworkMtx() {
  static std::mutex m;
  return m;
}

// 写一条统一格式日志行（级别显式），直写 C stdio（不经 std::cout/cerr sink，避免二次前缀）。线程安全。
// 用途：① 语义级别与流不符的调用点（如 DEBUG）② 框架日志(writeFramework)。msg 结尾换行会被去掉再补单个 \n。
inline void writeLine(const char* level, const char* ctx, const char* msg, size_t len, bool toStderr) {
  static const int pid = static_cast<int>(::getpid());
  std::tm tm = TimeUtil::utcToBizTmZone(std::time(nullptr), bizTzRef().c_str());
  char ts[20];
  std::strftime(ts, sizeof(ts), "%Y/%m/%d %H:%M:%S", &tm);
  size_t n = len;
  while (n > 0 && (msg[n - 1] == '\n' || msg[n - 1] == '\r')) --n;
  FILE* out = toStderr ? stderr : stdout;
  std::lock_guard<std::mutex> lk(frameworkMtx());
  std::fprintf(out, "[C++] %d  - %s  %s [%s] %.*s\n", pid, ts, level, ctx, static_cast<int>(n), msg);
  std::fflush(out);
}
inline void writeLine(const char* level, const char* ctx, const std::string& msg, bool toStderr) {
  writeLine(level, ctx, msg.data(), msg.size(), toStderr);
}

// 解析业务日志正文里的 [ctx] 前缀；没有则回退 App，保证最终总有 [ctx] 段
inline void splitCtxAndMessage(const std::string& line, std::string& ctx, std::string& msg) {
  ctx = "App";
  msg = line;
  if (line.empty() || line[0] != '[') return;
  const size_t end = line.find("] ");
  if (end == std::string::npos || end <= 1) return;
  ctx = line.substr(1, end - 1);
  msg = line.substr(end + 2);
}

// 行缓冲 streambuf：逐字符累积到 thread_local 行缓冲，遇 '\n' 拼前缀后「整行」原子写出底层流。
// 每线程独立累积，避免多线程把半行交错拼进同一缓冲；仅「整行写出」持全局锁，保证行与行不交织。
class LineStreamBuf : public std::streambuf {
 public:
  LineStreamBuf(std::streambuf* dest, const char* level) : dest_(dest), level_(level) {}

 protected:
  int_type overflow(int_type ch) override {
    if (traits_type::eq_int_type(ch, traits_type::eof())) return traits_type::not_eof(ch);
    const char c = traits_type::to_char_type(ch);
    // 前缀构造万一回环写入本流：直写底层，避免递归污染 thread_local 行缓冲
    if (inEmit()) {
      dest_->sputc(c);
      return ch;
    }
    std::string& line = tlsLine();
    if (c == '\n') {
      emit(line);
      line.clear();
    } else {
      line.push_back(c);
    }
    return ch;
  }

  int sync() override {
    // 正常路径行已在 '\n' 冲出；仅残留（无结尾换行）时补冲，避免丢尾
    if (!inEmit()) {
      std::string& line = tlsLine();
      if (!line.empty()) {
        emit(line);
        line.clear();
      }
    }
    return dest_->pubsync();
  }

 private:
  static std::string& tlsLine() {
    thread_local std::string s;
    return s;
  }
  static bool& inEmit() {
    thread_local bool b = false;
    return b;
  }
  static std::mutex& mtx() {
    static std::mutex m;
    return m;
  }

  void emit(const std::string& line) {
    std::string ctx;
    std::string msg;
    splitCtxAndMessage(line, ctx, msg);
    writeLine(level_, ctx.c_str(), msg, level_[0] != ' ');
  }

  std::streambuf* dest_;
  const char* level_;
};

// ===== 框架日志（Drogon/Trantor）统一格式化 =====
// trantor 自带 async logger 直写 fd，绕过 std::cout/std::cerr，不被上面的 streambuf sink 覆盖。
// 通过 trantor::Logger::setOutputFunction 把 trantor 已格式化的整行作为 message 包进统一信封：
//   [C++] PID  - time  LEVEL [trantor] <trantor 原始行>
// 并按行内级别 token 决定 stream（WARN/ERROR/FATAL → stderr）。

// 从 trantor 已格式化行里探测级别（token 形如 " INFO "/" ERROR "），返回 5 字符 nest 标签并设置 toStderr
inline const char* detectTrantorLevel(const char* msg, uint64_t len, bool& toStderr) {
  const std::string s(msg, static_cast<size_t>(len));
  if (s.find(" ERROR ") != std::string::npos || s.find(" FATAL ") != std::string::npos) { toStderr = true; return "ERROR"; }
  if (s.find(" WARN ") != std::string::npos) { toStderr = true; return " WARN"; }
  if (s.find(" DEBUG ") != std::string::npos) { toStderr = false; return "DEBUG"; }
  if (s.find(" TRACE ") != std::string::npos) { toStderr = false; return "TRACE"; }
  toStderr = false;
  return "  LOG";
}

// 截去 trantor 原始时间戳/线程/级别前缀，只保留业务消息段，避免双层格式
inline std::string trimFrameworkMessage(const char* msg, uint64_t len) {
  std::string s(msg, static_cast<size_t>(len));
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
  static const char* tokens[] = {" TRACE ", " DEBUG ", " INFO ", " WARN ", " ERROR ", " FATAL "};
  for (const char* token : tokens) {
    const size_t pos = s.find(token);
    if (pos == std::string::npos) continue;
    size_t start = pos + std::char_traits<char>::length(token);
    while (start < s.size() && s[start] == ' ') start++;
    return s.substr(start);
  }
  return s;
}

// 框架日志（trantor 整行）——剥掉其自带前缀后包进统一信封
inline void writeFramework(const char* level, const char* ctx, const char* msg, uint64_t len, bool toStderr) {
  const std::string body = trimFrameworkMessage(msg, len);
  writeLine(level, ctx, body, toStderr);
}

// main() 早期调用一次（放在 Env::get() 之前，见 bizTzRef 说明）；静态实例存活至进程结束。
inline void install() {
  static LineStreamBuf coutBuf(std::cout.rdbuf(), "  LOG");
  static LineStreamBuf cerrBuf(std::cerr.rdbuf(), "ERROR");
  std::cout.rdbuf(&coutBuf);
  std::cerr.rdbuf(&cerrBuf);
}

}  // namespace NestLog

#endif
