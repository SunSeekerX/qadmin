<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="参数名称" prop="configName">
        <el-input
          v-model="queryParams.configName"
          placeholder="请输入参数名称"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="参数键名" prop="configKey">
        <el-input
          v-model="queryParams.configKey"
          placeholder="请输入参数键名"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="系统内置" prop="configType">
        <el-select v-model="queryParams.configType" placeholder="系统内置" clearable>
          <el-option v-for="dict in sys_yes_no" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="创建时间" style="width: 308px">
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
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:config:add'])"
          >新增</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button
          type="success"
          plain
          icon="Edit"
          :disabled="single"
          @click="handleUpdate" v-if="hasPermiOr(['system:config:edit'])"
          >修改</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['system:config:remove'])" :title="`是否确认删除参数编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['system:config:export'])"
          >导出</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button type="danger" plain icon="Refresh" @click="handleRefreshCache" v-if="hasPermiOr(['system:config:remove'])"
          >刷新缓存</el-button
        >
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:config"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="configList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="55" align="center" />
      <VirtualTableColumn width="100" label="参数主键" align="center" prop="configId" />
      <VirtualTableColumn width="160" label="参数名称" align="center" prop="configName" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="160" label="参数键名" align="center" prop="configKey" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="200" label="参数键值" align="center" prop="configValue" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="110" label="系统内置" align="center" prop="configType">
        <template #default="scope">
          <dict-tag :options="sys_yes_no" :value="scope.row.configType" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="200" label="备注" align="center" prop="remark" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210">
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="200" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <!-- 操作列纯 HTML button + 整格委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:config:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:config:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 添加或修改参数配置对话框 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '500px'" append-to-body>
      <el-form ref="configRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="参数名称" prop="configName">
          <el-input v-model="form.configName" placeholder="请输入参数名称" />
        </el-form-item>
        <el-form-item label="参数键名" prop="configKey">
          <el-input v-model="form.configKey" placeholder="请输入参数键名" />
        </el-form-item>
        <el-form-item label="参数键值" prop="configValue">
          <el-input v-model="form.configValue" placeholder="请输入参数键值" />
        </el-form-item>
        <el-form-item label="系统内置" prop="configType">
          <el-radio-group v-model="form.configType">
            <el-radio v-for="dict in sys_yes_no" :key="dict.value" :value="dict.value">{{ dict.label }}</el-radio>
          </el-radio-group>
        </el-form-item>
        <el-form-item label="备注" prop="remark">
          <el-input v-model="form.remark" type="textarea" placeholder="请输入内容" />
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" @click="submitForm">确 定</el-button>
          <el-button @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Config">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as config from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const { proxy } = getCurrentInstance()
const { sys_yes_no } = proxy.useDict('sys_yes_no')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除参数编号为"${row.configId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const configList = ref([])
const open = ref(false)
const loading = ref(true)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:config', 10),
    configName: undefined,
    configKey: undefined,
    configType: undefined,
  },
  rules: {
    configName: [{ required: true, message: '参数名称不能为空', trigger: 'blur' }],
    configKey: [{ required: true, message: '参数键名不能为空', trigger: 'blur' }],
    configValue: [{ required: true, message: '参数键值不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询参数列表 */
const getList = async () => {
  loading.value = true
  const response = await config.listConfig(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  configList.value = response.data.rows
  total.value = response.data.total
}
/** 取消按钮 */
function cancel() {
  open.value = false
  reset()
}
/** 表单重置 */
function reset() {
  form.value = {
    configId: undefined,
    configName: undefined,
    configKey: undefined,
    configValue: undefined,
    configType: 'Y',
    remark: undefined,
  }
  proxy.resetForm('configRef')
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
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.configId)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
/** 新增按钮操作 */
function handleAdd() {
  reset()
  open.value = true
  title.value = '添加参数'
}
/** 修改按钮操作 */
const handleUpdate = async (row) => {
  reset()
  const configId = row?.configId ?? ids.value
  const response = await config.getConfig(configId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改参数'
}
/** 提交按钮 */
const submitForm = () => {
  proxy.$refs['configRef'].validate(async (valid) => {
    if (!valid) return
    if (form.value.configId != undefined) {
      const res = await config.updateConfig(form.value)
      if (!res) return
      modal.msgSuccess('修改成功')
    } else {
      const res = await config.addConfig(form.value)
      if (!res) return
      modal.msgSuccess('新增成功')
    }
    open.value = false
    getList()
  })
}
/** 删除按钮操作 */
const handleDelete = async (row) => {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const configIds = row?.configId ?? ids.value
  const res = await config.delConfig(configIds)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}
const exportLoading = ref(false)
/** 导出按钮操作 */
function handleExport() {
  exportLoading.value = true
  proxy
    .download(
      'system/config/export',
      {
        ...queryParams.value,
      },
      `config_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}
/** 刷新缓存按钮操作 */
const handleRefreshCache = async () => {
  const res = await config.refreshConfigCache()
  if (!res) return
  modal.msgSuccess('刷新缓存成功')
}

getList()
</script>
