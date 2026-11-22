<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="任务名称" prop="jobName">
        <el-input
          v-model="queryParams.jobName"
          placeholder="请输入任务名称"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="任务组名" prop="jobGroup">
        <el-select v-model="queryParams.jobGroup" placeholder="请选择任务组名" clearable style="width: calc(240px * var(--admin-field-scale))">
          <el-option v-for="dict in sys_job_group" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="执行状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="请选择执行状态" clearable style="width: calc(240px * var(--admin-field-scale))">
          <el-option v-for="dict in sys_common_status" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="执行时间" style="width: 308px">
        <el-date-picker
          v-model="dateRange"
          value-format="YYYY-MM-DD HH:mm:ss"
          type="daterange"
          :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
          range-separator="-"
          start-placeholder="开始日期"
          end-placeholder="结束日期"
        ></el-date-picker>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:job:remove'])" :title="`是否确认删除调度日志编号为&quot;${ids}&quot;的数据项?`" width="320" @confirm="handleDelete">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:job:remove'])" title="是否确认清空所有调度日志数据项?" width="280" @confirm="handleClean">
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['monitor:job:export'])"
          >导出</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Close" @click="handleClose">关闭</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="monitor:job_log"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="jobLogList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="55" align="center" />
      <VirtualTableColumn label="日志编号" width="80" align="center" prop="jobLogId" />
      <VirtualTableColumn width="160" label="任务名称" align="center" prop="jobName" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="160" label="任务组名" align="center" prop="jobGroup" :show-overflow-tooltip="true">
        <template #default="scope">
          <dict-tag :options="sys_job_group" :value="scope.row.jobGroup" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="200" label="调用目标字符串" align="center" prop="invokeTarget" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="200" label="日志信息" align="center" prop="jobMessage" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="110" label="执行状态" align="center" prop="status">
        <template #default="scope">
          <dict-tag :options="sys_common_status" :value="scope.row.status" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="执行时间" align="center" prop="createTime" width="210">
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="150" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['monitor:job:query'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="view"><el-icon><View /></el-icon><span>详细</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 调度日志详细 -->
    <el-dialog title="调度日志详细" v-model="open" :width="isMobile ? '95%' : '700px'" append-to-body>
      <el-form :model="form" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="日志序号：">{{ form.jobLogId }}</el-form-item>
            <el-form-item label="任务名称：">{{ form.jobName }}</el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="任务分组：">{{ form.jobGroup }}</el-form-item>
            <el-form-item label="执行时间：">{{ formatDateTime(form.createTime) }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="调用方法：">{{ form.invokeTarget }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="日志信息：">{{ form.jobMessage }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="执行状态：">
              <div v-if="form.status == 0">正常</div>
              <div v-else-if="form.status == 1">失败</div>
            </el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="异常信息：" v-if="form.status == 1">{{ form.exceptionInfo }}</el-form-item>
          </el-col>
        </el-row>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button @click="open = false">关 闭</el-button>
        </div>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="JobLog">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import { getJob } from '@/admin/libs/http_api.js'
import { listJobLog, delJobLog, cleanJobLog } from '@/admin/libs/http_api.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import * as tab from '@/admin/libs/tab.js'

const { proxy } = getCurrentInstance()
const { sys_common_status, sys_job_group } = proxy.useDict('sys_common_status', 'sys_job_group')

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本表无 tooltip / 二次确认，故不挂 TablePopperHost、不取 openConfirm
const { btn } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  view: (row) => handleView(row),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const jobLogList = ref([])
const open = ref(false)
const loading = ref(true)
const ids = ref([])
const multiple = ref(true)
const total = ref(0)
const dateRange = ref([])
const route = useRoute()

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('monitor:job_log', 10),
    dictName: undefined,
    dictType: undefined,
    status: undefined,
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询调度日志列表 */
const getList = async () => {
  loading.value = true
  const response = await listJobLog(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  jobLogList.value = response.data.rows
  total.value = response.data.total
}
// 返回按钮
function handleClose() {
  const obj = { path: '/admin/monitor/job' }
  tab.closeOpenPage(obj)
}
/** 搜索按钮操作 */
function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}
/** 重置按钮操作 */
function resetQuery() {
  dateRange.value = []
  proxy.resetForm('queryRef')
  handleQuery()
}
// 多选框选中数据
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.jobLogId)
  multiple.value = !selection.length
}
/** 详细按钮操作 */
function handleView(row) {
  open.value = true
  form.value = row
}
/** 删除按钮操作 */
const handleDelete = async () => {
  const res = await delJobLog(ids.value)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}
/** 清空按钮操作 */
const handleClean = async () => {
  const res = await cleanJobLog()
  if (!res) return
  getList()
  modal.msgSuccess('清空成功')
}
const exportLoading = ref(false)
/** 导出按钮操作 */
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'monitor/jobLog/export',
      {
        ...queryParams.value,
      },
      `job_log_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

;(async () => {
  const jobId = route.params && route.params.jobId
  if (jobId !== undefined && jobId != 0) {
    const response = await getJob(jobId)
    if (!response) return
    queryParams.value.jobName = response.data.jobName
    queryParams.value.jobGroup = response.data.jobGroup
    getList()
  } else {
    getList()
  }
})()

getList()
</script>
