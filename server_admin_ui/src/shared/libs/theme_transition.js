import '@/shared/styles/theme_transition.css'

let restoreFrame = 0

// 主题提交期间关闭整页过渡, 待 Vue 更新与首帧绘制完成后恢复 hover/focus 等交互动画.
export const beginThemeChange = () => {
  const root = document.documentElement
  root.setAttribute('data-theme-changing', '')
  cancelAnimationFrame(restoreFrame)
  restoreFrame = requestAnimationFrame(() => {
    restoreFrame = requestAnimationFrame(() => {
      root.removeAttribute('data-theme-changing')
      restoreFrame = 0
    })
  })
}
