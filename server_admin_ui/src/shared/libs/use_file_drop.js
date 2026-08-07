import { ref, toValue } from 'vue'

// 把 input 的 accept 串（".json,.txt,image/*,audio/*" 等）解析成匹配器，判定 File 是否合规。
// 支持三种 token：扩展名(.json)、通配 MIME(image/*)、精确 MIME(application/json)。空 accept=不限。
const makeAcceptMatcher = (accept) => {
  if (!accept || !accept.trim()) return () => true
  const tokens = accept.split(',').map((s) => s.trim().toLowerCase()).filter(Boolean)
  if (!tokens.length) return () => true
  const exts = tokens.filter((t) => t.startsWith('.'))
  const wildcards = tokens.filter((t) => t.endsWith('/*')).map((t) => t.slice(0, -1)) // "image/"
  const exacts = tokens.filter((t) => t.includes('/') && !t.endsWith('/*'))
  return (file) => {
    const name = (file.name || '').toLowerCase()
    const type = (file.type || '').toLowerCase()
    if (exts.some((ext) => name.endsWith(ext))) return true
    if (type && wildcards.some((w) => type.startsWith(w))) return true
    if (type && exacts.includes(type)) return true
    // 文件无 MIME（部分系统拖拽 .bin 等）时仅能靠扩展名；扩展名也不中则判不合规
    return false
  }
}

// 拖拽文件到区域的通用 composable（跨 admin/client 复用，纯 Vue 无 Element Plus）。
// onFiles(File[]) 只在「有合规文件」时调用，收到的已是过滤后的合规集合。
// opts:
//   accept   与 input 的 accept 同格式的类型合同；拖入不合规文件被过滤，全部不合规时调 onReject。
//   disabled 忙态守卫，可传 boolean / ref / getter；为真时 dragenter/over/drop 全短路、遮罩不亮、不触发 onFiles。
//   onReject(rejectedFiles) 有文件被类型过滤时回调（调用方 toast「不支持的文件类型」）。
export const useFileDrop = (onFiles, opts = {}) => {
  const { accept = '', disabled = false, onReject = null } = opts
  // accept 支持 string / ref / getter：每次 drop 时按当前值构建匹配器，适配「随端点类型动态变化的 accept」
  const matcherFor = () => makeAcceptMatcher(toValue(accept))
  const isDisabled = () => !!toValue(disabled)

  const dragging = ref(false)
  // 只对「拖文件」生效：拖元素/文本（如列表内拖拽排序）dataTransfer.types 不含 'Files'，不亮遮罩、不误触发
  const hasFiles = (e) => Array.from(e.dataTransfer?.types || []).includes('Files')
  // dragenter/dragleave 会在 wrapper 内子元素之间冒泡触发，用进入深度计数防遮罩闪烁
  let depth = 0
  const onDragEnter = (e) => {
    if (isDisabled() || !hasFiles(e)) return
    e.preventDefault()
    depth++
    dragging.value = true
  }
  const onDragOver = (e) => {
    if (isDisabled() || !hasFiles(e)) return
    e.preventDefault()
  }
  const onDragLeave = (e) => {
    if (!dragging.value) return
    e.preventDefault()
    if (--depth <= 0) {
      depth = 0
      dragging.value = false
    }
  }
  const onDrop = (e) => {
    if (isDisabled() || !hasFiles(e)) return
    e.preventDefault()
    depth = 0
    dragging.value = false
    const all = Array.from(e.dataTransfer?.files || [])
    if (!all.length) return
    const matches = matcherFor()
    const ok = all.filter(matches)
    const rejected = all.filter((f) => !matches(f))
    if (rejected.length && onReject) onReject(rejected)
    if (ok.length) onFiles(ok)
  }
  return { dragging, onDragEnter, onDragOver, onDragLeave, onDrop }
}

// 读多个文件文本并按换行合并（文本解析类导入用；解析器多为按行/JSON 数组，合并成一份文本再解析）
export const readFilesAsText = async (files) => (await Promise.all(files.map((f) => f.text()))).join('\n')
