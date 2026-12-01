<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="请求地址" prop="requestUrl">
        <el-input v-model="queryParams.requestUrl" placeholder="请输入请求地址" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="处理状态" prop="processStatus">
        <el-select v-model="queryParams.processStatus" placeholder="处理状态" clearable style="width: calc(160px * var(--admin-field-scale))">
          <el-option label="未处理" value="0" />
          <el-option label="已处理" value="1" />
          <el-option label="已忽略" value="2" />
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
      storage-key="infra:api_error_log"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="logList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="用户" align="center" prop="userId" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="方法" align="center" prop="requestMethod" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="请求地址" align="center" prop="requestUrl" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="异常类" align="center" prop="exceptionName" :show-overflow-tooltip="true" />
      <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
      <VirtualTableColumn label="处理状态" align="center" width="100">
        <template #default="scope">
          <span :class="tag({ type: processTag(scope.row.processStatus) })">{{ processLabel(scope.row.processStatus) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="320">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button type="button" :class="btn({ link: true, type: 'info' })" data-act="view"><el-icon><View /></el-icon><span>详情</span></button>
            <button v-if="hasPermiOr(['infra:api-error-log:edit'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="processed">已处理</button>
            <button v-if="hasPermiOr(['infra:api-error-log:edit'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="ignored">忽略</button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <el-dialog title="异常详情" v-model="open" :width="isMobile ? '95%' : '800px'" append-to-body>
      <el-descriptions :column="2" border>
        <el-descriptions-item label="请求地址">{{ detail.requestMethod }} {{ detail.requestUrl }}</el-descriptions-item>
        <el-descriptions-item label="用户/IP">{{ detail.userId }} / {{ detail.userIp }}</el-descriptions-item>
        <el-descriptions-item label="异常类" :span="2">{{ detail.exceptionName }}</el-descriptions-item>
        <el-descriptions-item label="异常消息" :span="2">{{ detail.exceptionMessage }}</el-descriptions-item>
      </el-descriptions>
      <div class="mt-3 text-sm text-gray-500">堆栈</div>
      <el-input :model-value="detail.exceptionStackTrace" type="textarea" :rows="12" readonly />
    </el-dialog>
  </div>
</template>

<script setup name="ApiErrorLog">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listApiErrorLog, processApiErrorLog } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本表无 tooltip / 二次确认，故不挂 TablePopperHost、不取 openConfirm
const { btn, tag } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  view: (row) => handleView(row),
  processed: (row) => handleProcess(row, '1'),
  ignored: (row) => handleProcess(row, '2'),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const logList = ref([])
const loading = ref(true)
const total = ref(0)
const open = ref(false)
const detail = ref({})

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('infra:api_error_log', 10),
    requestUrl: undefined,
    processStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

const processLabel = (s) => (s === '1' ? '已处理' : s === '2' ? '已忽略' : '未处理')
const processTag = (s) => (s === '1' ? 'success' : s === '2' ? 'info' : 'danger')

async function getList() {
  loading.value = true
  const response = await listApiErrorLog(queryParams.value)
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

function handleView(row) {
  detail.value = row
  open.value = true
}

async function handleProcess(row, status) {
  const res = await processApiErrorLog(row.id, status)
  if (!res) return
  modal.msgSuccess('操作成功')
  getList()
}

getList()
</script>
