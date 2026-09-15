# 通用前端细则

修改或评审 Vue 界面时读取。Element Plus 章节只用于采用该库的页面；client 是否使用该库以其目录规则为准，不能据此引入。

## 前端

### 通用（Vue 技术栈）

- css 用原子化工具类（tailwind 语法系），具体引擎（tailwind/UnoCSS 等）由项目规定
- 时间统一格式化为 YYYY-MM-DD HH:mm:ss，时间库由项目规定（经 lib 入口导出）
- 包管理器由项目 CLAUDE.md 规定
- 文字最小 14px
- 交互优先级：能点击就不让输入；必须输入时做「可选项 + 允许输入」（select + allow-create），不做纯手敲；常用值、枚举、固定选项一律给成可点选的 option
- 已确认不会 reject 的 http_api 封装不重复 try-catch；其他异步调用按实际契约处理
- 导入分组：外部库顶部（@scope/pkg 如 element-plus 算外部），项目内（@/、./、../）在下、中间空一行，@/ 在前相对在后，段内不强制；.vue 只规范 <script> 块
- 导入路径写全后缀：项目内导入一律写到真实文件——目录补 /index.vue 或 /index.js，单文件补 .vue/.js/.ts（TS 不认 .vue 省略解析，会报 Cannot find module）

### Element Plus（适用 Element Plus 技术栈）

- prop 类型严格匹配：el-input-number 只接受 Number|Null，后端字符串在加载/保存边界转换、转字符串前用 Number.isFinite() 防 "NaN" 写回；el-switch(Boolean)/el-select(匹配 option 值类型)/el-slider(Number) 同理
- 禁用 Element Plus 2.x→3.0 废弃 API（老→新）：group 内 el-radio/el-checkbox 选项值 label→value 且不绑 nil——"全部/不限"档用 value="" 等哨兵、提交时再转回 undefined（:value="undefined" 照样告警；单独 el-checkbox 用 label 作显示文本不告警）；true-label/false-label→true-value/false-value；el-link :underline="false"→underline="never"；el-pagination small→size="small"；el-button type="text"→type="link"；el-dialog/el-drawer #title slot→#header（title prop 不废弃，el-alert/el-menu/el-sub-menu 的 title slot 也不受影响，勿误改）；v-infinite-scroll 指令→el-scrollbar

### Pinia Store

- 按功能分区，用 // ========== xxx ========== 分隔
- 每个分区：数据 ref 在前，方法紧跟其后
- 导出时拍平，用注释分组
- 调用：store.tags / store.fetchTags() / store.getTagName(id)
