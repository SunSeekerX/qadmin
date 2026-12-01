<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="表名称" prop="tableName">
        <el-input
          v-model="queryParams.tableName"
          placeholder="请输入表名称"
          clearable
          class="field-w-40"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="表描述" prop="tableComment">
        <el-input
          v-model="queryParams.tableComment"
          placeholder="请输入表描述"
          clearable
          class="field-w-40"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="创建时间" style="width: 308px">
        <el-date-picker
          v-model="dateRange"
          value-format="YYYY-MM-DD"
          type="daterange"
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
        <el-button type="primary" plain icon="Download" @click="handleBatchGen" v-if="hasPermiOr(['tool:gen:code'])"
          >生成</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button type="info" plain icon="Upload" @click="openImportTable" v-if="hasPermiOr(['tool:gen:import'])"
          >导入</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button
          type="success"
          plain
          icon="Edit"
          :disabled="single"
          @click="handleEditTable" v-if="hasPermiOr(['tool:gen:edit'])"
          >修改</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['tool:gen:remove'])" :title="`是否确认删除表编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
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
      storage-key="tool:gen"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="tableList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" align="center" width="55"></VirtualTableColumn>
      <VirtualTableColumn label="序号" type="index" width="50" align="center">
        <template #default="scope">
          <span>{{ (queryParams.pageNum - 1) * queryParams.pageSize + scope.$index + 1 }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="160" label="表名称" align="center" prop="tableName" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="200" label="表描述" align="center" prop="tableComment" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="150" label="实体" align="center" prop="className" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="更新时间" align="center" prop="updateTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.updateTime) }}</span></template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="340" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['tool:gen:preview'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="preview"><el-icon><View /></el-icon><span>预览</span></button>
            <button v-if="hasPermiOr(['tool:gen:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>编辑</span></button>
            <button v-if="hasPermiOr(['tool:gen:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            <button v-if="hasPermiOr(['tool:gen:edit'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="synchDb"><el-icon><Refresh /></el-icon><span>同步</span></button>
            <button v-if="hasPermiOr(['tool:gen:code'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="genTable"><el-icon><Download /></el-icon><span>生成代码</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
    <!-- 预览界面 -->
    <el-dialog :title="preview.title" v-model="preview.open" width="80%" append-to-body class="dialog-tall">
      <el-tabs v-model="preview.activeName" class="dialog-tabs-fixed">
        <el-tab-pane
          v-for="(value, key) in preview.data"
          :label="key.substring(key.lastIndexOf('/') + 1)"
          :name="key"
          :key="key"
        >
          <el-link
            underline="never"
            icon="DocumentCopy"
            v-copyText="value"
            v-copyText:callback="copyTextSuccess"
            style="float: right"
            >&nbsp;复制</el-link
          >
          <pre>{{ value }}</pre>
        </el-tab-pane>
      </el-tabs>
    </el-dialog>
    <import-table ref="importRef" @ok="handleQuery" />
  </div>
</template>

<script setup name="Gen">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as gen from '@/admin/libs/http_api.js'
import router from '@/admin/router/index.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { download } from '@/admin/libs/download.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import { formatDateTime } from '@/shared/libs/lib.js'
import importTable from './importTable.vue'

const route = useRoute()
const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  preview: (row) => handlePreview(row),
  edit: (row) => handleEditTable(row),
  genTable: (row) => handleGenTable(row),
  // 破坏性/有副作用操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除表编号为"${row.tableId}"的数据项？`, () => handleDelete(row), { width: 320 }),
  synchDb: (row, el) => openConfirm(el, `确认要强制同步"${row.tableName}"表结构吗？`, () => handleSynchDb(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const tableList = ref([])
const loading = ref(true)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const tableNames = ref([])
const dateRange = ref([])
const uniqueId = ref('')

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('tool:gen', 10),
    tableName: undefined,
    tableComment: undefined,
  },
  preview: {
    open: false,
    title: '代码预览',
    data: {},
    activeName: '',
  },
})

const { queryParams, preview } = toRefs(data)

onActivated(() => {
  const time = route.query.t
  if (time != null && time != uniqueId.value) {
    uniqueId.value = time
    queryParams.value.pageNum = Number(route.query.pageNum)
    dateRange.value = []
    proxy.resetForm('queryRef')
    getList()
  }
})

/** 查询表集合 */
const getList = async () => {
  loading.value = true
  const response = await gen.listTable(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetTooltip()
  resetConfirm()
  tableList.value = response.data.rows
  total.value = response.data.total
}
/** 搜索按钮操作 */
function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}
/** 行级生成：自定义路径写磁盘，否则下载单表 zip */
const handleGenTable = async (row) => {
  if (row.genType === '1') {
    const res = await gen.genCode(row.tableName)
    if (!res) return
    modal.msgSuccess('成功生成到自定义路径：' + row.genPath)
  } else {
    download.zip('/tool/gen/batchGenCode?tables=' + row.tableName, 'qadmin.zip')
  }
}
/** 工具栏批量生成：下载选中表的 zip */
const handleBatchGen = () => {
  if (!tableNames.value.length) {
    modal.msgError('请选择要生成的数据')
    return
  }
  download.zip('/tool/gen/batchGenCode?tables=' + tableNames.value.join(','), 'qadmin.zip')
}
/** 同步数据库操作 */
const handleSynchDb = async (row) => {
  const res = await gen.synchDb(row.tableName)
  if (!res) return
  modal.msgSuccess('同步成功')
}
/** 打开导入表弹窗 */
function openImportTable() {
  proxy.$refs['importRef'].show()
}
/** 重置按钮操作 */
function resetQuery() {
  dateRange.value = []
  proxy.resetForm('queryRef')
  handleQuery()
}
/** 预览按钮 */
const handlePreview = async (row) => {
  const response = await gen.previewTable(row.tableId)
  if (!response) return
  preview.value.data = response.data
  preview.value.activeName = Object.keys(response.data)[0]
  preview.value.open = true
}
/** 复制代码成功 */
function copyTextSuccess() {
  modal.msgSuccess('复制成功')
}
// 多选框选中数据
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.tableId)
  tableNames.value = selection.map((item) => item.tableName)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
/** 修改按钮操作 */
function handleEditTable(row) {
  const tableId = row.tableId || ids.value[0]
  router.push({ path: '/admin/tool/gen-edit/index/' + tableId, query: { pageNum: queryParams.value.pageNum } })
}
/** 删除按钮操作 */
// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await gen.delTable(row?.tableId ?? ids.value)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
