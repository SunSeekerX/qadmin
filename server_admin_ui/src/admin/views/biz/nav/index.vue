<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="字典名称" prop="dictName">
        <el-input
          v-model="queryParams.dictName"
          placeholder="请输入字典名称"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="字典类型" prop="dictType">
        <el-input
          v-model="queryParams.dictType"
          placeholder="请输入字典类型"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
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
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['biz:nav:add'])">新增</el-button>
      </el-col>
      <!-- <el-col :span="1.5">
        <el-button
          type="success"
          plain
          icon="Edit"
          :disabled="single"
          @click="handleUpdate" v-if="hasPermiOr(['system:dict:edit'])"
          >修改</el-button
        >
      </el-col> -->
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['biz:nav:remove'])" :title="batchDeleteConfirmTitle" width="360" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <!-- <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['system:dict:export'])"
          >导出</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-button type="danger" plain icon="Refresh" @click="handleRefreshCache" v-if="hasPermiOr(['system:dict:remove'])"
          >刷新缓存</el-button
        >
      </el-col> -->
      <!-- <right-toolbar @queryTable="getList"></right-toolbar> -->
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="biz:nav"
      @pagination="getList"
    />
    <VirtualTable row-key="id" ref="tableRef" v-loading="loading" :data="dataList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="55" align="center" />
      <VirtualTableColumn width="100" label="id" align="center" prop="id" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="160" label="分类名称" align="center" prop="name" :show-overflow-tooltip="true" />
      <VirtualTableColumn prop="sort" label="排序" width="120"><template #default="{ row }"><InlineNumber :row="row" field="sort" :min="0" :disabled="!(hasPermiOr(['biz:nav:edit']))" :save="value => saveSort(row, value)" /></template></VirtualTableColumn>
      <VirtualTableColumn width="200" label="备注" align="center" prop="remark" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="修改时间" align="center" prop="updateTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.updateTime) }}</span>
        </template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="340" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button type="button" :class="btn({ link: true, type: 'info' })" data-act="websites"><el-icon><Search /></el-icon><span>查看网址</span></button>
            <button v-if="hasPermiOr(['biz:nav:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['biz:nav:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />


    <!-- 添加或修改参数配置对话框 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '500px'" append-to-body :close-on-click-modal="false">
      <el-form ref="modifyRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="名称" prop="name">
          <el-input v-model="form.name" placeholder="请输入名称"> </el-input>
        </el-form-item>
        <el-form-item label="显示排序" prop="sort">
          <el-input-number v-model="form.sort" controls-position="right" :min="0" />
        </el-form-item>
        <el-form-item label="备注" prop="remark">
          <el-input v-model="form.remark" type="textarea" placeholder="请输入内容"></el-input>
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" @click="submitForm">确 定</el-button>
          <el-button @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="Dict">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import useAppStore from '@/admin/store/modules/app.js'
import useDictStore from '@/admin/store/modules/dict.js'
import * as type from '@/admin/libs/http_api.js'
import router from '@/admin/router/index.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as api from './http_api.js'
import { buildNavCategoryDeleteConfirm } from './nav_delete_confirm.js'

const saveSort = async (row, sort) => {
  const detail = await api.getNavCategory(row.id)
  if (detail?.code !== 200) return detail
  return api.updateNavCategory(row.id, { ...detail.data, sort })
}

const { proxy } = getCurrentInstance()
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  websites: (row) => router.push(`/biz/nav/websites/index/${row.id}`),
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，明确提示分类名称及连带删除全部网站
  delete: (row, el) => openConfirm(el, buildNavCategoryDeleteConfirm(row), () => handleDelete(row), { width: 360 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const dataList = ref([])
const open = ref(false)
const loading = ref(true)
const ids = ref([])
const selectedRows = ref([])
const batchDeleteConfirmTitle = computed(() => buildNavCategoryDeleteConfirm(selectedRows.value))
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])

const data = reactive({
  form: {
    sort: 0,
  },
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('biz:nav', 10),
    dictName: undefined,
    dictType: undefined,
  },
  rules: {
    name: [{ required: true, message: '名称不能为空', trigger: 'blur' }],
    sort: [{ required: true, message: '显示排序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询列表 */
async function getList() {
  loading.value = true
  const response = await api.listNavCategory(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetTooltip()
  resetConfirm()
  dataList.value = response.data.rows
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
    id: undefined,
    name: undefined,
    sort: undefined,
    remark: undefined,
  }
  proxy.resetForm('modifyRef')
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
/** 新增按钮操作 */
function handleAdd() {
  reset()
  open.value = true
  title.value = '添加'
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  selectedRows.value = selection
  ids.value = selection.map((item) => item.id)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
function clearSelection() {
  tableRef.value?.clearSelection()
  selectedRows.value = []
  ids.value = []
  single.value = true
  multiple.value = true
}
/** 修改按钮操作 */
async function handleUpdate(row) {
  reset()
  const id = row.id || ids.value
  const response = await api.getNavCategory(id)
  if (!response) return
  form.value.id = response.data.id
  form.value.name = response.data.name
  form.value.sort = response.data.sort
  form.value.remark = response.data.remark
  open.value = true
  title.value = '修改'
}
/** 提交按钮 */
function submitForm() {
  proxy.$refs['modifyRef'].validate(async (valid) => {
    if (!valid) return
    const apiCall = form.value.id != undefined ? api.updateNavCategory(form.value.id, form.value) : api.addNavCategory(form.value)
    const res = await apiCall
    if (!res) return
    modal.msgSuccess(form.value.id != undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}
/** 删除按钮操作 */
// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
async function handleDelete(row) {
  const dataIds = row?.id ?? ids.value
  const idList = [].concat(dataIds).filter((id) => id != null)
  if (!idList.length) return
  const res = await api.delNavCategory(idList)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}
const exportLoading = ref(false)
/** 导出按钮操作 */
function handleExport() {
  exportLoading.value = true
  proxy
    .download(
      'system/dict/type/export',
      {
        ...queryParams.value,
      },
      `dict_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}
/** 刷新缓存按钮操作 */
async function handleRefreshCache() {
  const res = await type.refreshDictCache()
  if (!res) return
  modal.msgSuccess('刷新成功')
  useDictStore().cleanDict()
}

getList()
</script>
