<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="网站名称" prop="name">
        <el-input
          v-model="queryParams.name"
          placeholder="请输入网站名称"
          clearable
          class="field-w-48"
          @keyup.enter="handleQuery"
          @clear="handleQuery"
        />
      </el-form-item>
      <el-form-item label="网址" prop="url">
        <el-input
          v-model="queryParams.url"
          placeholder="请输入网址"
          clearable
          class="field-w-56"
          @keyup.enter="handleQuery"
          @clear="handleQuery"
        />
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
        <el-popconfirm v-if="hasPermiOr(['biz:nav:remove'])" :title="`是否确认删除&quot;${ids}&quot;的数据项？`" width="300" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Close" @click="handleClose">关闭</el-button>
      </el-col>
      <!-- <right-toolbar @queryTable="getList"></right-toolbar> -->
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="biz:nav_websites"
      @pagination="getList"
    />
    <VirtualTable row-key="id" ref="tableRef" v-loading="loading" :data="dataList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="55" align="center" />
      <VirtualTableColumn width="160" label="网站名称" align="center" prop="name" />
      <VirtualTableColumn width="180" label="url" align="center" prop="url" />
      <VirtualTableColumn width="200" label="描述" align="center" prop="description" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="110" label="color" align="center" prop="color" />
      <VirtualTableColumn prop="sort" label="排序" width="120"><template #default="{ row }"><InlineNumber :row="row" field="sort" :min="0" :disabled="!(hasPermiOr(['biz:nav:edit']))" :save="value => saveSort(row, value)" /></template></VirtualTableColumn>
      <VirtualTableColumn width="200" label="备注" align="center" prop="remark" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210">
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="200" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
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
      <el-form ref="dataRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="网站名称" prop="name">
          <el-input v-model="form.name" placeholder="请输入网站名称" />
        </el-form-item>
        <el-form-item label="url" prop="url">
          <el-input v-model="form.url" placeholder="请输入 url" />
        </el-form-item>
        <el-form-item label="描述" prop="description">
          <el-input v-model="form.description" placeholder="请输入描述" />
        </el-form-item>
        <el-form-item label="color" prop="color">
          <el-input v-model="form.color" placeholder="请输入背景颜色" />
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

<script setup name="Data">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import * as modal from '@/admin/libs/modal.js'
import * as tab from '@/admin/libs/tab.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper, createRowActionHandler } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import * as api from './http_api.js'

const saveSort = async (row, sort) => {
  const detail = await api.getWebsite(row.id)
  if (detail?.code !== 200) return detail
  return api.updateWebsite(row.id, { ...detail.data, sort })
}

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除"${row.id}"的数据项？`, () => handleDelete(row), { width: 300 }),
}

const onActionClick = createRowActionHandler(actionHandlers)

const dataList = ref([])
const open = ref(false)
const loading = ref(true)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const route = useRoute()

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('biz:nav_websites', 10),
    name: undefined,
    url: undefined,
  },
  rules: {
    name: [{ required: true, message: '网站名称不能为空', trigger: 'blur' }],
    url: [{ required: true, message: 'url不能为空', trigger: 'blur' }],
    description: [{ required: false, message: '描述不能为空', trigger: 'blur' }],
    sort: [{ required: true, message: '显示排序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询网站列表 */
async function getList() {
  loading.value = true
  const response = await api.listNavCategoryWebsites(route.params.id, queryParams.value)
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
    url: undefined,
    description: undefined,
    color: undefined,
    sort: 0,
    categoryId: parseInt(route.params.id),
    remark: undefined,
  }
  proxy.resetForm('dataRef')
}
/** 搜索按钮操作 */
function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}
/** 返回按钮操作 */
function handleClose() {
  const obj = { path: '/admin/biz/nav' }
  tab.closeOpenPage(obj)
}
/** 重置按钮操作 */
function resetQuery() {
  queryParams.value.name = undefined
  queryParams.value.url = undefined
  proxy.resetForm('queryRef')
  handleQuery()
}
/** 新增按钮操作 */
function handleAdd() {
  reset()
  open.value = true
  title.value = '添加网站'
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.id)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
/** 修改按钮操作 */
async function handleUpdate(row) {
  reset()
  const id = row.id || ids.value
  const response = await api.getWebsite(id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改'
}
/** 提交按钮 */
function submitForm() {
  proxy.$refs['dataRef'].validate(async (valid) => {
    if (!valid) return
    const apiCall = form.value.id != undefined ? api.updateWebsite(form.value.id, form.value) : api.addWebsite(form.value)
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
  const res = await api.delWebsite([].concat(dataIds))
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

if (route?.params?.id) {
  getList()
}
</script>
