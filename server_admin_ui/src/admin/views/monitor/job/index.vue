<template>
  <div class="app-container relative flex flex-col gap-2 min-h-0" :class="isMobile ? 'h-auto' : 'md:h-full'">
    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      quick-label="状态"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.jobName"
        placeholder="任务名称"
        aria-label="任务名称"
        clearable
        class="!field-w-40"
        @clear="handleQuery"
      />
      <el-select
        v-model="queryParams.jobGroup"
        filterable
        clearable
        placeholder="任务组名"
        aria-label="任务组名"
        class="!field-w-36"
        @change="handleQuery"
      >
        <el-option v-for="dict in sys_job_group" :key="dict.value" :label="dict.label" :value="dict.value" />
      </el-select>

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button @click="resetQuery">重置</el-button>
        <el-button icon="Refresh" :loading="loading" @click="getList">刷新</el-button>
        <span
          v-if="hasPermiOr(['monitor:job:add', 'monitor:job:query', 'monitor:job:export'])"
          class="h-4 w-px bg-[var(--el-border-color)] mx-0.5"
          aria-hidden="true"
        />
        <el-button v-if="hasPermiOr(['monitor:job:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
        <el-button v-if="hasPermiOr(['monitor:job:query'])" type="info" plain icon="Operation" @click="handleJobLog()">调度日志</el-button>
        <el-button
          v-if="hasPermiOr(['monitor:job:export'])"
          type="warning"
          plain
          icon="Download"
          :loading="exportLoading"
          @click="handleExport"
        >导出</el-button>
      </template>
    </AdminFilterBar>

    <div
      v-if="hasPermiOr(['monitor:job:edit', 'monitor:job:remove'])"
      class="shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0"
    >
      <span class="text-[var(--el-text-color-secondary)] tabular-nums">已选 {{ ids.length }} 项</span>
      <el-button
        v-if="hasPermiOr(['monitor:job:edit'])"
        type="success"
        plain
        icon="Edit"
        :disabled="single"
        @click="handleUpdate()"
      >修改</el-button>
      <el-popconfirm
        v-if="hasPermiOr(['monitor:job:remove'])"
        :title="`是否确认删除定时任务编号为&quot;${ids}&quot;的数据项?`"
        width="320"
        @confirm="handleDelete()"
      >
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="monitor:job"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="jobList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="jobId"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="任务编号" width="84" align="center" prop="jobId">
          <template #default="{ row }">
            <CopyText :value="row.jobId" class="font-mono tabular-nums" nowrap />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="190" label="任务名称 / 任务组" prop="jobName">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.jobName" class="font-medium text-[var(--el-text-color-primary)]" nowrap />
              <dict-tag :options="sys_job_group" :value="row.jobGroup" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn min-width="260" label="调用目标 / Cron" prop="invokeTarget">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.invokeTarget" class="font-mono" nowrap />
              <div class="flex items-center gap-1.5 min-w-0 max-w-full text-[var(--el-text-color-secondary)]">
                <span class="shrink-0">Cron</span>
                <CopyText :value="row.cronExpression" class="font-mono min-w-0" nowrap />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn width="96" label="状态" align="center" prop="status">
          <template #default="{ row }">
            <el-switch
              v-model="row.status"
              active-value="0"
              inactive-value="1"
              @change="handleStatusChange(row)"
            />
          </template>
        </VirtualTableColumn>
        <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
        <VirtualTableColumn
          width="285"
          label="操作"
          align="left"
          class-name="small-padding fixed-width table-action-cell"
          :fixed="isMobile ? false : 'right'"
        >
          <template #default="{ row }">
            <div class="table-action-stack" @click="onActionClick($event, row)">
              <div class="table-action-row" v-if="hasPermiOr(['monitor:job:edit', 'monitor:job:remove'])">
                <button v-if="hasPermiOr(['monitor:job:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit">
                  <el-icon><Edit /></el-icon><span>修改</span>
                </button>
                <button v-if="hasPermiOr(['monitor:job:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete">
                  <el-icon><Delete /></el-icon><span>删除</span>
                </button>
                <button v-if="hasPermiOr(['monitor:job:edit'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="run">
                  <el-icon><CaretRight /></el-icon><span>执行一次</span>
                </button>
              </div>
              <div class="table-action-row" v-if="hasPermiOr(['monitor:job:query'])">
                <button v-if="hasPermiOr(['monitor:job:query'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="view">
                  <el-icon><View /></el-icon><span>任务详细</span>
                </button>
                <button v-if="hasPermiOr(['monitor:job:query'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="jobLog">
                  <el-icon><Operation /></el-icon><span>调度日志</span>
                </button>
              </div>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改定时任务对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(760px, calc(100vw - 24px))"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="jobRef" v-config-diff="formDiff" :inert="submitting" :disabled="submitting" :model="form" :rules="rules" label-position="top" class="admin-form-grid">
        <el-form-item label="任务名称" prop="jobName">
          <el-input v-model="form.jobName" placeholder="请输入任务名称" />
        </el-form-item>
        <el-form-item label="任务分组" prop="jobGroup" data-config-key="jobGroup">
          <el-select v-model="form.jobGroup" filterable placeholder="请选择任务分组" class="!w-full">
            <el-option v-for="dict in sys_job_group" :key="dict.value" :label="dict.label" :value="dict.value" />
          </el-select>
        </el-form-item>
        <el-form-item prop="invokeTarget" class="admin-form-span-2" data-config-key="invokeTarget">
          <template #label>
            <span class="inline-flex items-center gap-1">
              <span>调用方法</span>
              <el-tooltip placement="top">
                <template #content>
                  <div>
                    Bean调用示例：ryTask.ryParams('ry')
                    <br />Class类调用示例：com.qadmin.quartz.task.RyTask.ryParams('ry')
                    <br />参数说明：支持字符串，布尔类型，长整型，浮点型，整型
                  </div>
                </template>
                <el-icon><question-filled /></el-icon>
              </el-tooltip>
            </span>
          </template>
          <el-input v-model="form.invokeTarget" placeholder="请输入调用目标字符串" />
        </el-form-item>
        <el-form-item label="Cron 表达式" prop="cronExpression" class="admin-form-span-2" data-config-key="cronExpression">
          <el-input v-model="form.cronExpression" placeholder="请输入 cron 执行表达式">
            <template #append>
              <el-button type="primary" @click="handleShowCron">生成表达式</el-button>
            </template>
          </el-input>
        </el-form-item>
        <el-form-item label="执行策略" prop="misfirePolicy" class="admin-form-span-2" data-config-key="misfirePolicy">
          <el-radio-group v-model="form.misfirePolicy">
            <el-radio-button value="1">立即执行</el-radio-button>
            <el-radio-button value="2">执行一次</el-radio-button>
            <el-radio-button value="3">放弃执行</el-radio-button>
          </el-radio-group>
        </el-form-item>
        <el-form-item label="是否并发" prop="concurrent" data-config-key="concurrent">
          <el-radio-group v-model="form.concurrent">
            <el-radio-button value="0">允许</el-radio-button>
            <el-radio-button value="1">禁止</el-radio-button>
          </el-radio-group>
        </el-form-item>
        <el-form-item v-if="form.jobId !== undefined" label="状态" prop="status" data-config-key="status">
          <el-radio-group v-model="form.status">
            <el-radio v-for="dict in sys_job_status" :key="dict.value" :value="dict.value">{{ dict.label }}</el-radio>
          </el-radio-group>
        </el-form-item>
        <el-form-item v-if="tenantEnable" label="租户范围" prop="tenantScope" class="admin-form-span-2" data-config-key="tenantScope">
          <el-radio-group v-model="form.tenantScope">
            <el-radio-button value="0">系统级</el-radio-button>
            <el-radio-button value="1">按租户遍历</el-radio-button>
          </el-radio-group>
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button :disabled="submitting" @click="cancel">取消</el-button>
          <el-button v-if="form.jobId !== undefined" :loading="submitting" @click="submitForm(false)">保存</el-button>
          <el-button type="primary" :loading="submitting" @click="submitForm(true)">保存并关闭</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />

    <el-dialog
      title="Cron 表达式生成器"
      v-model="openCron"
      width="min(920px, calc(100vw - 24px))"
      align-center
      append-to-body
      destroy-on-close
      :close-on-click-modal="false"
    >
      <Crontab ref="crontabRef" :expression="expression" @hide="openCron = false" @fill="crontabFill" />
    </el-dialog>

    <AdminDetailDrawer
      :model-value="openView"
      title="任务详情"
      :subtitle="detailRow?.jobId ? `#${detailRow.jobId} · ${detailRow.jobName || ''}` : ''"
      :mono-subtitle="false"
      size="720px"
      :items="jobList"
      :current-item="detailRow"
      row-key="jobId"
      :loading="detailLoading"
      :error="detailError"
      retryable
      @update:model-value="onDetailVisibleChange"
      @navigate="handleView"
      @retry="retryDetail"
    >
      <template v-if="detailRow" #badge>
        <AdminStatusDot
          :type="String(detailRow.status) === '0' ? 'success' : 'warning'"
          :label="String(detailRow.status) === '0' ? '正常' : '暂停'"
          :pulse="String(detailRow.status) === '0'"
        />
      </template>

      <template v-if="detailRow && hasPermiOr(['monitor:job:query'])" #links>
        <el-button plain icon="Operation" @click="handleJobLog(detailRow)">查看调度日志</el-button>
      </template>

      <template v-if="detailRow">
        <AdminKvGrid title="任务配置" :items="detailItems" />
        <AdminCodeViewer title="调用目标方法" :value="detailRow.invokeTarget" placeholder="未配置调用目标" max-height="180px" />
      </template>

      <template #footer-left>
        <el-button v-if="detailRow && hasPermiOr(['monitor:job:edit'])" type="primary" plain icon="Edit" @click="openEditFromDetail">修改任务</el-button>
      </template>
      <template #footer>
        <el-button @click="openView = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup name="Job">
import { computed, getCurrentInstance, reactive, ref, toRefs } from 'vue'
import { useRouter } from 'vue-router'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import Crontab from '@/admin/components/Crontab/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as job from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper, createRowActionHandler } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { env } from '@/shared/libs/env.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const router = useRouter()
const { proxy } = getCurrentInstance()
const { sys_job_group, sys_job_status } = proxy.useDict('sys_job_group', 'sys_job_status')
const tableRef = ref(null)
const jobRef = ref(null)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位从 appStore.size 派生。
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

// 多租户开关：关闭时隐藏任务的租户范围选择
const tenantEnable = env.tenantEnable

const jobList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const exportLoading = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const openView = ref(false)
const detailRow = ref(null)
const detailLoading = ref(false)
const detailError = ref('')
const openCron = ref(false)
const expression = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('monitor:job', 10),
    jobName: undefined,
    jobGroup: undefined,
    status: undefined,
  },
  rules: {
    jobName: [{ required: true, message: '任务名称不能为空', trigger: 'blur' }],
    invokeTarget: [{ required: true, message: '调用目标字符串不能为空', trigger: 'blur' }],
    cronExpression: [{ required: true, message: 'cron执行表达式不能为空', trigger: 'change' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const defaultJobForm = () => ({
  jobId: undefined,
  jobName: undefined,
  jobGroup: undefined,
  invokeTarget: undefined,
  cronExpression: undefined,
  misfirePolicy: '1',
  concurrent: '1',
  status: '0',
  tenantScope: '0',
})
const formDiff = useConfigDiff(form, defaultJobForm, {
  ignore: ['id', 'jobId', 'jobName', 'remark'],
  enabled: open,
  skipWhen: (path, cur) => (path === 'status' && cur?.jobId === undefined) || (path === 'tenantScope' && !tenantEnable),
})

const jobGroupFormat = (row) => proxy.selectDictLabel(sys_job_group.value, row.jobGroup)
const misfireLabel = (value) => ({ 0: '默认策略', 1: '立即执行', 2: '执行一次', 3: '放弃执行' })[String(value ?? '')] ?? String(value ?? '-')
const concurrentLabel = (value) => (String(value) === '0' ? '允许' : String(value) === '1' ? '禁止' : '-')
const tenantScopeLabel = (value) => (String(value) === '1' ? '按租户遍历' : '系统级')

const statusQuickOptions = computed(() => [
  { label: '全部状态', value: '' },
  ...(sys_job_status.value || []).map((dict) => ({
    label: dict.label,
    value: dict.value,
    dot: String(dict.value) === '0' ? 'success' : String(dict.value) === '1' ? 'warning' : 'info',
  })),
])

const detailItems = computed(() => {
  const row = detailRow.value
  if (!row) return []
  return [
    { label: '任务编号', value: row.jobId, valueClass: 'font-mono tabular-nums' },
    { label: '任务状态', value: String(row.status) === '0' ? '正常' : '暂停', dot: true, tagType: String(row.status) === '0' ? 'success' : 'warning', pulse: String(row.status) === '0' },
    { label: '任务名称', value: row.jobName },
    { label: '任务分组', value: jobGroupFormat(row) },
    { label: 'Cron 表达式', value: row.cronExpression, valueClass: 'font-mono' },
    { label: '下次执行时间', value: row.nextValidTime ? formatDateTime(row.nextValidTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '执行策略', value: misfireLabel(row.misfirePolicy) },
    { label: '是否并发', value: concurrentLabel(row.concurrent) },
    { label: '创建时间', value: row.createTime ? formatDateTime(row.createTime) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '租户范围', value: tenantScopeLabel(row.tenantScope), hidden: !tenantEnable },
  ]
})

const getList = async () => {
  loading.value = true
  const response = await job.listJob(queryParams.value)
  loading.value = false
  if (!response?.data) return
  resetTooltip()
  resetConfirm()
  jobList.value = response.data.rows ?? []
  total.value = response.data.total ?? 0
}

const normalizeJobForm = (source = {}) => ({
  ...source,
  misfirePolicy: String(source.misfirePolicy ?? '1'),
  concurrent: String(source.concurrent ?? '1'),
  status: String(source.status ?? '0'),
  tenantScope: String(source.tenantScope ?? '0'),
})

const reset = () => {
  form.value = {
    jobId: undefined,
    jobName: undefined,
    jobGroup: undefined,
    invokeTarget: undefined,
    cronExpression: undefined,
    misfirePolicy: '1',
    concurrent: '1',
    status: '0',
    tenantScope: '0',
  }
  jobRef.value?.resetFields()
}

const cancel = () => {
  open.value = false
  reset()
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  void getList()
}

const onStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.jobName = undefined
  queryParams.value.jobGroup = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.jobId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const handleStatusChange = async (row) => {
  const text = row.status === '0' ? '启用' : '停用'
  try {
    await modal.confirm(`确认要"${text}""${row.jobName}"任务吗?`)
  } catch {
    row.status = row.status === '0' ? '1' : '0'
    return
  }
  const res = await job.changeJobStatus(row.jobId, row.status)
  if (!res) {
    row.status = row.status === '0' ? '1' : '0'
    return
  }
  modal.msgSuccess(`${text}成功`)
}

const handleRun = async (row) => {
  const res = await job.runJob(row.jobId, row.jobGroup, { silent: true, returnErrorBody: true })
  if (!res || res.abortType === 'abort' || res.code === 401) return
  if (res.abortType === 'timeout' || res.code === 408) {
    modal.msgWarning('执行请求超时，任务可能仍在后台运行或已完成，请前往调度日志确认结果')
    return
  }
  if (res.code === 200 || res.code == null) {
    modal.msgSuccess('执行成功')
    return
  }
  if (res.code === 601) {
    modal.msgWarning(res.msg || '执行警告')
    return
  }
  modal.msgError(res.code === 0 ? '后端接口连接异常' : (res.msg || '执行失败'))
}

let detailRevision = 0
const handleView = async (row) => {
  const current = ++detailRevision
  detailRow.value = row
  detailError.value = ''
  openView.value = true
  detailLoading.value = true
  const response = await job.getJob(row.jobId)
  if (current !== detailRevision) return
  detailLoading.value = false
  if (!response?.data) {
    detailError.value = '任务详情读取失败，请重试'
    return
  }
  detailRow.value = response.data
}

const retryDetail = () => {
  if (detailRow.value?.jobId) void handleView(detailRow.value)
}

const onDetailVisibleChange = (visible) => {
  openView.value = visible
  if (!visible) {
    detailRevision++
    detailRow.value = null
    detailError.value = ''
  }
}

const handleShowCron = () => {
  expression.value = form.value.cronExpression || ''
  openCron.value = true
}

const crontabFill = (value) => {
  form.value.cronExpression = value
}

const handleJobLog = (row) => {
  const jobId = row?.jobId || 0
  void router.push(`/admin/monitor/job-log/index/${jobId}`)
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '添加任务'
}

const handleUpdate = async (row) => {
  reset()
  const jobId = row?.jobId ?? ids.value[0]
  if (!jobId) return
  const response = await job.getJob(jobId)
  if (!response?.data) return
  form.value = normalizeJobForm(response.data)
  open.value = true
  title.value = '修改任务'
}

const openEditFromDetail = () => {
  const target = detailRow.value
  if (!target) return
  openView.value = false
  void handleUpdate(target)
}

const submitForm = async (closeAfterSave = true) => {
  if (submitting.value || !jobRef.value) return
  const valid = await jobRef.value.validate().catch(() => false)
  if (!valid) return
  submitting.value = true
  try {
    if (form.value.jobId !== undefined) {
      const res = await job.updateJob(form.value)
      if (!res) return
      modal.msgSuccess('修改成功')
      formDiff.markSaved()
      if (closeAfterSave) open.value = false
    } else {
      const res = await job.addJob(form.value)
      if (!res) return
      modal.msgSuccess('新增成功')
      if (res.data?.jobId !== undefined) {
        form.value.jobId = res.data.jobId
        title.value = '修改任务'
        formDiff.markSaved()
        if (closeAfterSave) open.value = false
      } else {
        open.value = false
      }
    }
    void getList()
  } finally {
    submitting.value = false
  }
}

// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await job.delJob(row?.jobId ?? ids.value)
  if (!res) return
  void getList()
  modal.msgSuccess('删除成功')
}

const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'monitor/job/export',
      {
        ...queryParams.value,
      },
      `job_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  view: (row) => handleView(row),
  jobLog: (row) => handleJobLog(row),
  delete: (row, el) => openConfirm(el, `是否确认删除定时任务编号为"${row.jobId}"的数据项?`, () => handleDelete(row), { width: 320 }),
  run: (row, el) => openConfirm(el, `确认要立即执行一次"${row.jobName}"任务吗?`, () => handleRun(row), { width: 300 }),
}

const onActionClick = createRowActionHandler(actionHandlers)

void getList()
</script>
