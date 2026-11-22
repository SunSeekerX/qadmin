<script>
import { defineComponent, h, inject, onUpdated } from 'vue'

import { VIRTUAL_TABLE } from '@/admin/libs/virtual_table_model.js'

// Column declarations own their render effect. Reading registered props in the
// table must not re-run this slot and create new inline callbacks or objects.
export default defineComponent({
  name: 'VirtualTableColumns',
  props: { renderColumns: Function },
  setup(props) {
    const table = inject(VIRTUAL_TABLE)
    onUpdated(table.orderColumns)
    return () => h('div', { class: 'virtual-table-columns', 'aria-hidden': true }, props.renderColumns?.())
  },
})
</script>

<style scoped>
.virtual-table-columns { display: none; }
</style>
