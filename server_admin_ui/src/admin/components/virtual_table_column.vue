<script>
import { defineComponent, h, inject, markRaw, onBeforeUnmount, onUpdated, provide, shallowRef } from 'vue'

import { VIRTUAL_COLUMN, VIRTUAL_TABLE } from '@/admin/libs/virtual_table_model.js'

// Explicit groups register their children. Leaf slots are retained, never
// executed with a fabricated row to discover column declarations.
export default defineComponent({
  name: 'VirtualTableColumn',
  inheritAttrs: false,
  props: {
    group: Boolean,
    type: { type: String, default: 'default' },
    label: String,
    prop: String,
    columnKey: String,
    width: [String, Number],
    minWidth: [String, Number],
    fixed: [Boolean, String],
    align: { type: String, default: 'left' },
    headerAlign: String,
    className: String,
    labelClassName: String,
    sortable: [Boolean, String],
    sortMethod: Function,
    sortBy: [String, Array, Function],
    sortOrders: { type: Array, default: () => ['ascending', 'descending', null] },
    selectable: Function,
    reserveSelection: Boolean,
    formatter: Function,
    semantic: String,
    index: [Number, Function],
    showOverflowTooltip: [Boolean, Object],
    resizable: { type: Boolean, default: true },
  },
  setup(props, { slots }) {
    const table = inject(VIRTUAL_TABLE)
    if (!table) throw new Error('VirtualTableColumn must be inside VirtualTable')
    const parentId = inject(VIRTUAL_COLUMN, null)
    const element = shallowRef(null)
    const id = table.nextColumnId()
    const record = markRaw({ id, parentId, props, slots, element })
    table.register(record)
    provide(VIRTUAL_COLUMN, id)
    onUpdated(table.orderColumns)
    onBeforeUnmount(() => table.unregister(id))
    return () => h('span', { ref: element, 'data-virtual-column': id }, props.group ? slots.default?.() : undefined)
  },
})
</script>
