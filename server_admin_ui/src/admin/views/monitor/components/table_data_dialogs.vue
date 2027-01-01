<template>
  <!-- 单元格预览 -->
  <el-dialog
    :model-value="cellPreviewVisible"
    :title="cellPreviewTitle"
    width="min(760px, calc(100vw - 24px))"
    align-center
    append-to-body
    destroy-on-close
    @update:model-value="$emit('update:cellPreviewVisible', $event)"
  >
    <AdminCodeViewer :title="cellPreviewTitle" :value="cellPreviewContent" default-tree max-height="60dvh" />
    <template #footer>
      <el-button @click="$emit('update:cellPreviewVisible', false)">关闭</el-button>
    </template>
  </el-dialog>

  <!-- 行详情 -->
  <el-dialog
    :model-value="rowDetailVisible"
    title="行详情"
    class="admin-dialog-table"
    width="min(1360px, calc(100vw - 48px))"
    align-center
    append-to-body
    destroy-on-close
    @update:model-value="$emit('update:rowDetailVisible', $event)"
  >
    <VirtualTable :data="rowDetailData" height="100%">
      <VirtualTableColumn label="列名" prop="column" width="240">
        <template #default="{ row }"><CopyText :value="row.column" class="font-mono" nowrap /></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="值" min-width="400">
        <template #default="{ row }">
          <span v-if="row.value === null" class="text-[var(--el-text-color-placeholder)] italic">NULL</span>
          <span
            v-else-if="isJsonOrLong(row.value)"
            class="text-[var(--el-color-primary)] cursor-pointer hover:underline"
            @click="$emit('preview-cell', row.column, row.value)"
          >{{ truncateText(row.value) }}</span>
          <CopyText v-else :value="row.value" />
        </template>
      </VirtualTableColumn>
    </VirtualTable>
    <template #footer>
      <el-button @click="$emit('update:rowDetailVisible', false)">关闭</el-button>
    </template>
  </el-dialog>
</template>

<script setup>
import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { isJsonOrLong, truncateText } from '../table_browser.js'

defineProps({
  cellPreviewVisible: { type: Boolean, default: false },
  cellPreviewTitle: { type: String, default: '' },
  cellPreviewContent: { type: String, default: '' },
  rowDetailVisible: { type: Boolean, default: false },
  rowDetailData: { type: Array, default: () => [] },
})

defineEmits(['update:cellPreviewVisible', 'update:rowDetailVisible', 'preview-cell'])
</script>
