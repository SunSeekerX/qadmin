// 所有契约的单一注册表：单后端 cases(01_base/03_biz) 与跨后端 compare(run_compare) 共用同一份。
// 加新契约只改这里——往 BASE 或 BIZ 数组里加一项，单后端测试和三端对比自动都覆盖到，杜绝两处 import 列表漂移。
import app from './base/app.contract'
import auth from './base/auth.contract'
import user from './base/user.contract'
import role from './base/role.contract'
import dept from './base/dept.contract'
import menu from './base/menu.contract'
import dict from './base/dict.contract'
import config from './base/config.contract'
import post from './base/post.contract'
import notice from './base/notice.contract'
import monitor from './base/monitor.contract'

import i18n from './biz/i18n.contract'
import apiLog from './biz/api_log.contract'
import sensitiveWord from './biz/sensitive_word.contract'
import notify from './biz/notify.contract'
import nav from './biz/nav.contract'
import external from './biz/external.contract'
import monitorExtended from './biz/monitor_extended.contract'
import isay from './biz/isay.contract'
import tenant from './biz/tenant.contract'
import systemExtended from './biz/system_extended.contract'
import proxyPool from './biz/proxy_pool.contract'
import loginBoundary from './biz/login_boundary.contract'
import navBoundary from './biz/nav_boundary.contract'
import robustness from './biz/robustness.contract'
import protocolBoundary from './biz/protocol_boundary.contract'
import authBoundary from './biz/auth_boundary.contract'

// 基座模块契约（system/login/monitor 同构基座）
export const BASE_CONTRACTS = [app, auth, user, role, dept, menu, dict, config, post, notice, monitor]

// 业务模块契约（本地无外部依赖：需外部端点的用本地替身或只测配置层）
export const BIZ_CONTRACTS = [i18n, apiLog, sensitiveWord, notify, nav, external, monitorExtended, isay, tenant, systemExtended, proxyPool, loginBoundary, navBoundary, robustness, protocolBoundary, authBoundary]

// 全量契约：跨后端对比对所有只读端点逐个比，故吃全集（compare 内部自筛只读 success 端点）
export const ALL_CONTRACTS = [...BASE_CONTRACTS, ...BIZ_CONTRACTS]
