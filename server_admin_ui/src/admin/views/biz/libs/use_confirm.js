// src/views/biz/libs/use_confirm.js
// 二次确认弹窗封装: 返回 Promise<boolean>, 确认=true, 取消/关闭/ESC=false
// 用法:
//   const { confirm } = useConfirm()
//   if (!(await confirm('确定删除该项？', { title: '确认删除' }))) return
//   ...执行删除...
import { ElMessageBox } from 'element-plus'

export const useConfirm = () => {
  // message: 提示内容; options: { title, type, ...其余透传给 ElMessageBox.confirm }
  const confirm = (message, options = {}) => {
    const { title = '提示', type = 'warning', ...rest } = options
    return ElMessageBox.confirm(message, title, { type, ...rest })
      .then(() => true)
      .catch((e) => {
        // 用户取消/关闭/ESC: ElMessageBox reject 'cancel'/'close', 属正常流程, 静默返回 false
        if (e === 'cancel' || e === 'close') return false
        // 其余是真实错误(渲染失败/组件已卸载/参数异常等): 打印完整堆栈, 仍按未确认处理避免误执行危险操作
        console.error(e)
        return false
      })
  }
  return { confirm }
}
