import { copyToClipboard } from '@/admin/libs/modal.js'

/**
 * v-copyText 复制文本内容；v-copyText:callback 传「复制成功后」的回调
 *
 * [人工决策-2026-08-05 12:18:44] 两处修正（本指令是活链路，views/tool/gen 代码生成器预览页在用）：
 * ① 复制实现收口到 admin/libs/modal.js 的 copyToClipboard（底层 shared/libs/clipboard.js）：
 *    原先内联一份纯 document.execCommand（已废弃 API，不走 Clipboard API、不识别内嵌页权限失败），
 *    与统一入口构成「同一能力两个实现」。
 * ② 回调改为「仅复制真的成功才执行」：原实现丢弃了 copyTextToClipboard 的返回值、无条件调 el.$copyCallback，
 *    于是权限失败/嵌入页失败时 tool/gen 仍弹「复制成功」——用户以为模板已进剪贴板，实际是空的。
 *    统一入口失败时自己弹错误提示并返回 false，此处据此跳过回调，不再叠加一条假成功。
 */
export default {
  beforeMount(el, { value, arg }) {
    if (arg === 'callback') {
      el.$copyCallback = value
      return
    }
    el.$copyValue = value
    // notify 按「有没有 callback」决定，避免一次复制弹两条提示：
    // 挂了 :callback 的用法（如 tool/gen 的 copyTextSuccess）由回调自己弹，本入口就别弹；
    // 没挂 callback 的裸 v-copyText 则必须由入口弹，否则复制完全无反馈。
    // silent:true —— 复制的多是整份代码模板，提示里带上全文没有意义
    const handler = () => {
      copyToClipboard(el.$copyValue, { silent: true, notify: !el.$copyCallback }).then((ok) => {
        if (ok && el.$copyCallback) el.$copyCallback(el.$copyValue)
      }).catch((e) => console.error(e))
    }
    el.addEventListener('click', handler)
    el.$destroyCopy = () => el.removeEventListener('click', handler)
  },
}
