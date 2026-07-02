// CRUD 闭环测试：验证写操作 create→get→update→delete 闭环
// 任意时刻只跑一个后端；写接口未实现(404/501)的后端自动 skip 整组
import { runLifecycle } from '@/lib/lifecycle_runner'

import user from '@/contracts/lifecycle/user.lifecycle'
import role from '@/contracts/lifecycle/role.lifecycle'
import dept from '@/contracts/lifecycle/dept.lifecycle'
import menu from '@/contracts/lifecycle/menu.lifecycle'
import dict from '@/contracts/lifecycle/dict.lifecycle'
import config from '@/contracts/lifecycle/config.lifecycle'
import post from '@/contracts/lifecycle/post.lifecycle'
import notice from '@/contracts/lifecycle/notice.lifecycle'
import sensitiveWord from '@/contracts/lifecycle/sensitive_word.lifecycle'
import notify from '@/contracts/lifecycle/notify.lifecycle'
import nav from '@/contracts/lifecycle/nav.lifecycle'
import mailAccount from '@/contracts/lifecycle/mail_account.lifecycle'
import smsChannel from '@/contracts/lifecycle/sms_channel.lifecycle'
import isay from '@/contracts/lifecycle/isay.lifecycle'
import tenantPackage from '@/contracts/lifecycle/tenant_package.lifecycle'
import systemActions from '@/contracts/lifecycle/system_actions.lifecycle'
import navActions from '@/contracts/lifecycle/nav_actions.lifecycle'
import fileConfig from '@/contracts/lifecycle/file_config.lifecycle'
import mailTemplate from '@/contracts/lifecycle/mail_template.lifecycle'
import smsTemplate from '@/contracts/lifecycle/sms_template.lifecycle'
import socialClient from '@/contracts/lifecycle/social_client.lifecycle'
import tenant from '@/contracts/lifecycle/tenant.lifecycle'
import uploadActions from '@/contracts/lifecycle/upload_actions.lifecycle'
import proxyPool from '@/contracts/lifecycle/proxy_pool.lifecycle'
import proxyPoolRuntime from '@/contracts/lifecycle/proxy_pool_runtime.lifecycle'
import robustnessActions from '@/contracts/lifecycle/robustness_actions.lifecycle'
import rbacBoundary from '@/contracts/lifecycle/rbac_boundary.lifecycle'

export const LIFECYCLES = [user, role, dept, menu, dict, config, post, notice, sensitiveWord, notify, nav, mailAccount, smsChannel, isay, tenantPackage, systemActions, navActions, fileConfig, mailTemplate, smsTemplate, socialClient, tenant, uploadActions, proxyPool, proxyPoolRuntime, robustnessActions, rbacBoundary]

for (const lifecycle of LIFECYCLES) {
  runLifecycle(lifecycle)
}
