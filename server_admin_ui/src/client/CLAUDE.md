# CLAUDE.md - src/client

## 禁止使用 Element Plus

- 本目录（客户端前台）一律禁止使用 Element Plus：不 import element-plus（含 CSS/locale），不用 el-* / <ElXxx> 组件，不用 ElMessage/ElMessageBox/ElNotification/ElLoading 等 API，不用 --el-* CSS 变量
- 客户端 UI 用 UnoCSS 原子类 + 本目录自研组件（components/）实现，主题走 theme/ 体系
- 本规则仅限 src/client；管理端（src/ 其余目录）照常使用 Element Plus
