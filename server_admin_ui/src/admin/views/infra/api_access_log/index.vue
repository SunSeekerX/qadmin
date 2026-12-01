<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="请求地址" prop="requestUrl">
        <el-input v-model="queryParams.requestUrl" placeholder="请输入请求地址" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="用户" prop="userId">
        <UserSelect v-model="queryParams.userId" placeholder="全部用户" allow-manual-id storage-key="infra:api_access_user" class="field-w-52" @change="handleQuery" />
      </el-form-item>
      <el-form-item label="时间">
        <el-date-picker v-model="dateRange" value-format="YYYY-MM-DD HH:mm:ss" type="daterange" range-separator="-" start-placeholder="开始" end-placeholder="结束" :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]" />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['infra:api-access-log:remove'])" title="是否确认清空所有访问日志？" width="260" @confirm="handleClean">
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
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
      storage-key="infra:api_access_log"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="logList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80" />
      <VirtualTableColumn label="用户" align="center" prop="userId" width="80" />
      <VirtualTableColumn label="方法" align="center" prop="requestMethod" width="80" />
      <VirtualTableColumn label="请求地址" align="center" prop="requestUrl" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="IP" align="center" prop="userIp" width="130" />
      <VirtualTableColumn label="HTTP" align="center" prop="status" width="70" />
      <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
      <VirtualTableColumn label="业务码" align="center" prop="resultCode" width="70">
        <template #default="scope">
          <span :class="tag({ type: scope.row.resultCode === 200 ? 'success' : 'danger' })">{{ scope.row.resultCode }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn semantic="duration" label="耗时(ms)" align="center" prop="duration" width="90" />
      <VirtualTableColumn label="时间" align="center" prop="createTime" width="210">
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
    </VirtualTable>

  </div>
</template>

<script setup name="ApiAccessLog">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import UserSelect from '@/admin/views/system/components/user_select.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listApiAccessLog, cleanApiAccessLog } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯展示标签的 class [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本表无行内按钮/tooltip/二次确认，故只取 tag、不挂 TablePopperHost
const { tag } = useTablePopper(computed(() => appStore.size))

const logList = ref([])
const loading = ref(true)
const total = ref(0)
const dateRange = ref([])

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('infra:api_access_log', 10),
    requestUrl: undefined,
    userId: undefined,
  },
})
const { queryParams } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await listApiAccessLog(proxy.addDateRange(queryParams.value, dateRange.value))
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
  dateRange.value = []
  proxy.resetForm('queryRef')
  handleQuery()
}

async function handleClean() {
  const res = await cleanApiAccessLog()
  if (!res) return
  getList()
  modal.msgSuccess('清空成功')
}

getList()
</script>
