<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="系统模块" prop="title">
        <el-input
          v-model="queryParams.title"
          placeholder="请输入系统模块"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="操作人员" prop="operName">
        <el-input
          v-model="queryParams.operName"
          placeholder="请输入操作人员"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="类型" prop="businessType">
        <el-select v-model="queryParams.businessType" placeholder="操作类型" clearable style="width: calc(240px * var(--admin-field-scale))">
          <el-option v-for="dict in sys_oper_type" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="操作状态" clearable style="width: calc(240px * var(--admin-field-scale))">
          <el-option v-for="dict in sys_common_status" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="操作时间" style="width: 308px">
        <el-date-picker
          v-model="dateRange"
          value-format="YYYY-MM-DD HH:mm:ss"
          type="daterange"
          range-separator="-"
          start-placeholder="开始日期"
          end-placeholder="结束日期"
          :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        ></el-date-picker>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:operlog:remove'])" :title="`是否确认删除日志编号为&quot;${ids}&quot;的数据项?`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:operlog:remove'])" title="是否确认清空所有操作日志数据项?" width="280" @confirm="handleClean">
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['monitor:operlog:export'])"
          >导出</el-button
        >
      </el-col>
      <column-setting v-model="visibleColumns" :columns="COLUMN_DEFS" storage-key="monitor:operlog" />
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="monitor:operlog"
      @pagination="getList"
    />
    <VirtualTable
      ref="operlogRef"
      v-loading="loading"
      :data="operlogList"
      :height="tableMaxHeight"
      @selection-change="handleSelectionChange"
      :default-sort="defaultSort"
      @sort-change="handleSortChange"
    >
      <VirtualTableColumn type="selection" width="50" align="center" />
      <VirtualTableColumn v-if="showCol('operId')" width="100" label="日志编号" align="center" prop="operId" />
      <VirtualTableColumn v-if="showCol('title')" width="140" label="系统模块" align="center" prop="title" :show-overflow-tooltip="true" />
      <VirtualTableColumn v-if="showCol('businessType')" width="110" label="操作类型" align="center" prop="businessType">
        <template #default="scope">
          <dict-tag :options="sys_oper_type" :value="scope.row.businessType" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn
        v-if="showCol('operName')"
        label="操作人员"
        align="center"
        width="110"
        prop="operName"
        :show-overflow-tooltip="true"
        sortable="custom"
        :sort-orders="['descending', 'ascending', null]"
      />
      <VirtualTableColumn v-if="showCol('operIp')" label="主机" align="center" prop="operIp" width="130" :show-overflow-tooltip="true" />
      <VirtualTableColumn v-if="showCol('status')" width="110" label="操作状态" align="center" prop="status">
        <template #default="scope">
          <dict-tag :options="sys_common_status" :value="scope.row.status" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn
        v-if="showCol('operTime')"
        label="操作日期"
        align="center"
        prop="operTime"
        width="210"
        sortable="custom"
        :sort-orders="['descending', 'ascending', null]"
      >
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.operTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn
        v-if="showCol('costTime')"
        label="消耗时间"
        align="center"
        prop="costTime"
        width="110"
        :show-overflow-tooltip="true"
        sortable="custom"
        :sort-orders="['descending', 'ascending', null]"
      >
        <template #default="scope">
          <span>{{ scope.row.costTime }}毫秒</span>
        </template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="150" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['monitor:operlog:query'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="view"><el-icon><View /></el-icon><span>详细</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 操作日志详细 -->
    <el-dialog title="操作日志详细" v-model="open" :width="isMobile ? '95%' : '700px'" append-to-body>
      <el-form :model="form" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="操作模块：">{{ form.title }} / {{ typeFormat(form) }}</el-form-item>
            <el-form-item label="登录信息："
              >{{ form.operName }} / {{ form.operIp }} / {{ form.operLocation }}</el-form-item
            >
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="请求地址：">{{ form.operUrl }}</el-form-item>
            <el-form-item label="请求方式：">{{ form.requestMethod }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="操作方法：">{{ form.method }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="请求参数：">{{ form.operParam }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="返回参数：">{{ form.jsonResult }}</el-form-item>
          </el-col>
          <el-col :span="6" :xs="24">
            <el-form-item label="操作状态：">
              <div v-if="form.status === 0">正常</div>
              <div v-else-if="form.status === 1">失败</div>
            </el-form-item>
          </el-col>
          <el-col :span="8" :xs="24">
            <el-form-item label="消耗时间：">{{ form.costTime }}毫秒</el-form-item>
          </el-col>
          <el-col :span="10" :xs="24">
            <el-form-item label="操作时间：">{{ formatDateTime(form.operTime) }}</el-form-item>
          </el-col>
          <el-col :span="24">
            <el-form-item label="异常信息：" v-if="form.status === 1">{{ form.errorMsg }}</el-form-item>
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

<script setup name="Operlog">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listOperlog as list, delOperlog, cleanOperlog } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import ColumnSetting from '@/admin/components/ColumnSetting/index.vue'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_oper_type, sys_common_status } = proxy.useDict('sys_oper_type', 'sys_common_status')
const operlogRef = ref(null)
const tableMaxHeight = useTableMaxHeight(operlogRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本表无 tooltip / 行级二次确认（删除与清空的 popconfirm 在工具栏），故不挂 TablePopperHost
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

// 列设置：密集日志表列多，让用户自己收敛（选择列与操作列不可隐藏，故不进清单）。
// storage-key 用 <域>:<位置> 风格，与分页器「按位置记忆」同口径
const COLUMN_DEFS = [
  { key: 'operId', label: '日志编号' },
  { key: 'title', label: '系统模块' },
  { key: 'businessType', label: '操作类型' },
  { key: 'operName', label: '操作人员' },
  { key: 'operIp', label: '主机' },
  { key: 'status', label: '操作状态' },
  { key: 'operTime', label: '操作日期' },
  { key: 'costTime', label: '消耗时间' },
]
const visibleColumns = ref([])
const showCol = (key) => visibleColumns.value.includes(key)

const operlogList = ref([])
const open = ref(false)
const loading = ref(true)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])
const defaultSort = ref({ prop: 'operTime', order: 'descending' })

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('monitor:operlog', 10),
    title: undefined,
    operName: undefined,
    businessType: undefined,
    status: undefined,
  },
})

const { queryParams, form } = toRefs(data)

/** 查询登录日志 */
const getList = async () => {
  loading.value = true
  const response = await list(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  operlogList.value = response.data.rows
  total.value = response.data.total
}
/** 操作日志类型字典翻译 */
function typeFormat(row, column) {
  return proxy.selectDictLabel(sys_oper_type.value, row.businessType)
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
  queryParams.value.pageNum = 1
  proxy.$refs['operlogRef'].sort(defaultSort.value.prop, defaultSort.value.order)
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.operId)
  multiple.value = !selection.length
}
/** 排序触发事件 */
function handleSortChange({ prop, order }) {
  queryParams.value.orderByColumn = order ? prop : undefined
  queryParams.value.isAsc = order || undefined
  queryParams.value.pageNum = 1
  return getList()
}
/** 详细按钮操作 */
function handleView(row) {
  open.value = true
  form.value = row
}
/** 删除按钮操作 */
// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await delOperlog(row?.operId ?? ids.value)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}
/** 清空按钮操作 */
const handleClean = async () => {
  const res = await cleanOperlog()
  if (!res) return
  getList()
  modal.msgSuccess('清空成功')
}
const exportLoading = ref(false)
/** 导出按钮操作 */
function handleExport() {
  exportLoading.value = true
  proxy
    .download(
      'monitor/operlog/export',
      {
        ...queryParams.value,
      },
      `config_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

getList()
</script>
