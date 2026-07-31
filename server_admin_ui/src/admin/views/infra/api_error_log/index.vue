<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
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

    <el-table ref="tableRef" v-loading="loading" :data="logList" :max-height="tableMaxHeight">
      <el-table-column label="编号" align="center" prop="id" width="80" />
      <el-table-column label="用户" align="center" prop="userId" width="80" />
      <el-table-column label="方法" align="center" prop="requestMethod" width="80" />
      <el-table-column label="请求地址" align="center" prop="requestUrl" :show-overflow-tooltip="true" />
      <el-table-column label="异常类" align="center" prop="exceptionName" :show-overflow-tooltip="true" />
      <el-table-column label="处理状态" align="center" width="100">
        <template #default="scope">
          <el-tag :type="processTag(scope.row.processStatus)">{{ processLabel(scope.row.processStatus) }}</el-tag>
        </template>
      </el-table-column>
      <el-table-column label="时间" align="center" prop="createTime" width="210">
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button type="info" icon="View" @click="handleView(scope.row)">详情</el-button>
          <el-button type="info" @click="handleProcess(scope.row, '1')" v-if="hasPermiOr(['infra:api-error-log:edit'])">已处理</el-button>
          <el-button type="info" @click="handleProcess(scope.row, '2')" v-if="hasPermiOr(['infra:api-error-log:edit'])">忽略</el-button>
        </template>
      </el-table-column>
    </el-table>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="infra:api_error_log"
      @pagination="getList"
    />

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
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listApiErrorLog, processApiErrorLog } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const logList = ref([])
const loading = ref(true)
const showSearch = ref(true)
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
