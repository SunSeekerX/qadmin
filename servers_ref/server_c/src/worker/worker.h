// Worker 注册与心跳（pthread 定时循环）
// 跨语言协同契约：注册进 qadmin:workers Hash，写心跳 key（PX 30s，10s 续期）
// worker 标识用 hostname + pid，lang='c'（对齐 PHP/Python 的 {lang}_{hostname}_{pid} 风格）
#ifndef QADMIN_WORKER_H
#define QADMIN_WORKER_H

// 启动 worker 注册 + 后台心跳线程（detached）。进程启动时调用一次
void worker_start(void);

// 本进程 worker id（"c_{hostname}_{pid}"）。worker_start 后有效，之前返回空串
const char *worker_id(void);

#endif
