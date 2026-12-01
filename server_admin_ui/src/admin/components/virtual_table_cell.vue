<script>
import { Comment, defineComponent, h } from 'vue'
import get from 'lodash/get.js'

import { tableValueClass, tableValueDisplay } from '@/shared/libs/table_value.js'
import CopyText from '@/admin/components/CopyText/index.vue'

const statusLabels = { success: '成功', succeeded: '成功', completed: '已完成', complete: '已完成', active: '有效', ready: '就绪', running: '运行中',
  error: '错误', failed: '失败', failure: '失败', rejected: '已驳回', blocked: '已封锁', invalid: '失效', revoked: '已撤销',
  pending: '待处理', queued: '排队中', processing: '处理中', waiting: '等待中', retrying: '重试中', refunded: '已退款', refunding: '退款中',
  cancelled: '已取消', canceled: '已取消', disabled: '已停用', stopped: '已停止', expired: '已过期', inactive: '未启用', unknown: '未知',
  idle: '空闲', starting: '启动中', stopping: '停止中', ok: '正常', healthy: '正常' }
const statusText = (value) => value == null || value === '' ? '--' : statusLabels[String(value).toLowerCase()] ??
  (/[\u4e00-\u9fff]/.test(String(value)) ? String(value) : `未知: ${value}`)

// 读取本次 slot 产生的文字,不访问 DOM、不遍历整表、不改变业务枚举与交互节点.
const slotText = (nodes) => nodes.map(node => {
  if (typeof node === 'string' || typeof node === 'number') return String(node)
  if (node.type === Comment) return ''
  if (Array.isArray(node.children)) return slotText(node.children)
  if (typeof node.children === 'string') return node.children
  return String(node.props?.value ?? node.props?.placeholder ?? '')
}).join(' ').trim()

// Each cell owns its reactive reads, including existing scoped-slot templates.
export default defineComponent({
  name: 'VirtualTableCell',
  props: {
    column: { type: Object, required: true },
    scope: { type: Object, required: true },
    header: Boolean,
  },
  setup(props) {
    return () => {
      const { column, scope } = props
      if (props.header) return column.slots.header?.(scope) ?? column.label
      const content = column.slots.default?.(scope)
      if (content && !column.semantic) return content
      const value = column.property ? get(scope.row, column.property) : undefined
      if (!column.semantic) return content ?? (column.formatter ? column.formatter(scope.row, column, value, scope.$index) : value?.toString?.() ?? '')
      const formatted = content ? undefined : column.formatter ? column.formatter(scope.row, column, value, scope.$index) :
        column.semantic === 'status' ? statusText(value) : tableValueDisplay(column.semantic, value)
      const displayed = content ? slotText(content) || String(value ?? 'value') : formatted
      return h('span', { class: tableValueClass(column.semantic, displayed) }, content ?? h(CopyText, { value: value == null || value === '' ? '' : formatted, copyValue: value, placeholder: '未提供' }))
    }
  },
})
</script>
