<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="收件邮箱" prop="toMail">
        <el-input v-model="queryParams.toMail" placeholder="请输入收件邮箱" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="发送状态" prop="sendStatus">
        <el-select v-model="queryParams.sendStatus" placeholder="状态" clearable style="width: calc(140px * var(--admin-field-scale))">
          <el-option label="待发" value="0" />
          <el-option label="成功" value="1" />
          <el-option label="失败" value="2" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:mail_log"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="logList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="收件邮箱" align="center" prop="toMail" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="模板编码" align="center" prop="templateCode" width="140" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="主题" align="center" prop="title" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: statusTag(scope.row.sendStatus) })">{{ statusLabel(scope.row.sendStatus) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="失败原因" align="center" prop="errorMsg" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
    </VirtualTable>

  </div>
</template>

<script setup name="MailLog">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { listMailLog } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()

// 纯 HTML 标签的 class [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// 本表只有状态标签一处、无 tooltip/popconfirm，故不引 TablePopperHost
// tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { tag } = useTablePopper(computed(() => appStore.size))

const logList = ref([])
const loading = ref(true)
const total = ref(0)

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:mail_log', 10),
    toMail: undefined,
    sendStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

const statusLabel = (s) => (s === '1' ? '成功' : s === '2' ? '失败' : '待发')
const statusTag = (s) => (s === '1' ? 'success' : s === '2' ? 'danger' : 'info')

async function getList() {
  loading.value = true
  const response = await listMailLog(queryParams.value)
  loading.value = false
  if (!response) return
  logList.value = response.data.rows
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

getList()
</script>
