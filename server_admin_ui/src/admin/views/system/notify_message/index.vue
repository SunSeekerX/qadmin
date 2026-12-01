<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :quick-options="readStatusQuickOptions"
      :quick-value="queryParams.readStatus || ''"
      quick-label="状态"
      :show-form="false"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
    >
      <template #headerRight>
        <el-button type="primary" plain icon="Check" :disabled="loading" @click="handleReadAll">全部已读</el-button>
        <el-button :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :loading="loading" @click="getList">刷新</el-button>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button :loading="readingSelected" :disabled="multiple || loading || readingSelected" @click="handleReadSelected">所选已读</el-button>
      <el-popconfirm title="是否确认删除选中消息？" width="240" @confirm="handleDelete()">
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:notify_message"
      :auto-scroll="false"
      class="shrink-0"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="messageList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="id"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="分类 / 发送人" prop="templateType" min-width="165">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5 min-w-0">
              <div class="flex flex-wrap items-center gap-1.5 min-w-0">
                <span :class="tag({ effect: 'plain' })">{{ row.templateType || 'system' }}</span>
                <CopyText :value="row.templateNickname" placeholder="系统" class="font-medium text-[var(--el-text-color-primary)]" />
              </div>
              <CopyText v-if="row.templateCode" :value="row.templateCode" class="font-mono text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="消息内容" prop="templateContent" min-width="275">
          <template #default="{ row }">
            <div class="line-clamp-2 text-[var(--el-text-color-primary)]">
              <CopyText :value="row.templateContent" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="92">
          <template #default="{ row }">
            <AdminStatusDot :type="row.readStatus === '1' ? 'info' : 'danger'" :label="row.readStatus === '1' ? '已读' : '未读'" :pulse="row.readStatus === '0'" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="接收时间" prop="createTime" :width="timeColumnWidth" class-name="audit-date-time">
          <template #default="{ row }">
            <CopyText :value="row.createTime ? formatDateTime(row.createTime) : ''" :copy-value="row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="255">
          <template #default="{ row }">
            <div class="table-action-row" @click="onActionClick($event, row)">
              <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="detail"><span>详情</span></button>
              <button v-if="row.readStatus === '0'" type="button" :class="btn({ plain: true, type: 'info' })" data-act="read"><span>标记已读</span></button>
              <button type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <AdminDetailDrawer
      :model-value="Boolean(selectedMessage)"
      :title="selectedMessage ? `站内信 #${selectedMessage.id}` : '站内信详情'"
      :subtitle="selectedMessage ? `${selectedMessage.templateNickname || '系统'} · ${formatDateTime(selectedMessage.createTime)}` : ''"
      size="720px"
      :items="messageList"
      :current-item="selectedMessage"
      row-key="id"
      @update:model-value="(open) => { if (!open) selectedMessage = null }"
      @navigate="(row) => { selectedMessage = row }"
    >
      <template v-if="selectedMessage" #badge>
        <AdminStatusDot :type="selectedMessage.readStatus === '1' ? 'info' : 'danger'" :label="selectedMessage.readStatus === '1' ? '已读' : '未读'" :pulse="selectedMessage.readStatus === '0'" />
      </template>

      <template v-if="selectedMessage">
        <AdminKvGrid title="消息信息" :items="detailMetaItems" />
        <AdminCodeViewer title="消息正文" :value="selectedMessage.templateContent" placeholder="暂无消息内容" max-height="420px" />
      </template>

      <template #footer-left>
        <el-button v-if="selectedMessage && selectedMessage.readStatus === '0'" type="primary" plain @click="handleRead(selectedMessage)">标记已读</el-button>
        <el-button v-if="selectedMessage" plain @click="modal.copyToClipboard(JSON.stringify(selectedMessage, null, 2))">复制完整 JSON</el-button>
      </template>
      <template #footer>
        <el-button @click="selectedMessage = null">关闭</el-button>
      </template>
    </AdminDetailDrawer>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="NotifyMessage">
import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as notifyApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const tableRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeColumnWidth = ref(220)

const readStatusQuickOptions = [
  { label: '全部消息', value: '' },
  { label: '未读', value: '0', dot: 'danger' },
  { label: '已读', value: '1', dot: 'info' },
]

// 纯 HTML 按钮/标签的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  detail: (row) => { selectedMessage.value = row },
  read: (row) => handleRead(row),
  delete: (row, el) => openConfirm(el, '是否确认删除该条消息？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const messageList = ref([])
const loading = ref(true)
const total = ref(0)
const ids = ref([])
const multiple = ref(true)
const selectedMessage = ref(null)
const readingSelected = ref(false)

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:notify_message', 10),
    readStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

const detailMetaItems = computed(() => {
  const row = selectedMessage.value
  if (!row) return []
  return [
    { label: '消息编号', value: row.id, valueClass: 'font-mono tabular-nums' },
    { label: '阅读状态', value: row.readStatus, displayValue: row.readStatus === '1' ? '已读' : '未读', dot: true, tagType: row.readStatus === '1' ? 'info' : 'danger', pulse: row.readStatus === '0' },
    { label: '消息分类', value: row.templateType || 'system' },
    { label: '发送人', value: row.templateNickname || '系统' },
    { label: '模板编码', value: row.templateCode, valueClass: 'font-mono' },
    { label: '模板编号', value: row.templateId || '', valueClass: 'font-mono tabular-nums' },
    { label: '接收时间', value: row.createTime ? formatDateTime(row.createTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '已读时间', value: row.readTime ? formatDateTime(row.readTime) : '', placeholder: '未读', valueClass: 'font-mono tabular-nums', nowrap: true },
  ]
})

const getList = async () => {
  loading.value = true
  const response = await notifyApi.myNotifyList(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  messageList.value = response.data.rows
  total.value = response.data.total
  if (selectedMessage.value) {
    const matched = messageList.value.find((item) => item.id === selectedMessage.value.id)
    if (matched) selectedMessage.value = matched
  }
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.readStatus = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.readStatus = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.id)
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  multiple.value = true
}

const handleRead = async (row) => {
  const res = await notifyApi.readNotify([row.id])
  if (!res) return
  if (selectedMessage.value?.id === row.id) selectedMessage.value = { ...selectedMessage.value, readStatus: '1' }
  await getList()
}

const handleReadSelected = async () => {
  if (loading.value || readingSelected.value || !ids.value.length) return
  readingSelected.value = true
  try {
    const response = await notifyApi.readNotify([...ids.value])
    if (response) {
      modal.msgSuccess('所选消息已标记已读')
      clearSelection()
      await getList()
    }
  } finally {
    readingSelected.value = false
  }
}

const handleReadAll = async () => {
  const res = await notifyApi.readAllNotify()
  if (!res) return
  modal.msgSuccess('已全部标记已读')
  if (selectedMessage.value) selectedMessage.value = { ...selectedMessage.value, readStatus: '1' }
  await getList()
}

const handleDelete = async (row) => {
  const delIds = row?.id ? [row.id] : ids.value
  const res = await notifyApi.delNotifyMessage(delIds.join(','))
  if (!res) return
  if (selectedMessage.value && delIds.includes(selectedMessage.value.id)) selectedMessage.value = null
  clearSelection()
  await getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
