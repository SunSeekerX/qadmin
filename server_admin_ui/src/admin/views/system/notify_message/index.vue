<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="状态" prop="readStatus">
        <el-select v-model="queryParams.readStatus" placeholder="是否已读" clearable style="width: calc(160px * var(--admin-field-scale))">
          <el-option label="未读" value="0" />
          <el-option label="已读" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Check" @click="handleReadAll">全部已读</el-button>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm title="是否确认删除选中消息？" width="240" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:notify_message"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="messageList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="50" align="center" />
      <VirtualTableColumn label="分类" align="center" prop="templateType" width="100"  show-overflow-tooltip/>
      <VirtualTableColumn label="发送人" align="center" prop="templateNickname" width="120"  show-overflow-tooltip/>
      <VirtualTableColumn label="内容" align="center" prop="templateContent" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: scope.row.readStatus === '1' ? 'info' : 'danger' })">{{ scope.row.readStatus === '1' ? '已读' : '未读' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="200">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="scope.row.readStatus === '0'" type="button" :class="btn({ link: true, type: 'info' })" data-act="read"><span>标记已读</span></button>
            <button type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="NotifyMessage">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { myNotifyList, readNotify, readAllNotify, delNotifyMessage } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  read: (row) => handleRead(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, '是否确认删除该条消息？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const messageList = ref([])
const loading = ref(true)
const total = ref(0)
const ids = ref([])
const multiple = ref(true)

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:notify_message', 10),
    readStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await myNotifyList(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  messageList.value = response.data.rows
  total.value = response.data.total
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.id)
  multiple.value = !selection.length
}

async function handleRead(row) {
  const res = await readNotify([row.id])
  if (!res) return
  getList()
}

async function handleReadAll() {
  const res = await readAllNotify()
  if (!res) return
  modal.msgSuccess('已全部标记已读')
  getList()
}

async function handleDelete(row) {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const delIds = row?.id ? [row.id] : ids.value
  const res = await delNotifyMessage(delIds.join(','))
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
