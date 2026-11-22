<script>
import { defineComponent } from 'vue'
import get from 'lodash/get.js'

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
      if (column.slots.default) return column.slots.default(scope)
      const value = column.property ? get(scope.row, column.property) : undefined
      return column.formatter ? column.formatter(scope.row, column, value, scope.$index) : value?.toString?.() ?? ''
    }
  },
})
</script>
