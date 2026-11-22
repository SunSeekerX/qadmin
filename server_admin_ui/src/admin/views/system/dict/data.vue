<template>
  <div class="dialog-fill">
    <div class="mb-3 break-all text-[var(--el-text-color-secondary)]">字典类型: {{ dictType }}</div>
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="!isMobile" :label-position="isMobile ? 'top' : 'left'">
      <el-form-item label="字典标签" prop="dictLabel">
        <el-input
          v-model="queryParams.dictLabel"
          placeholder="请输入字典标签"
          clearable
          class="field-w-40"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" filterable placeholder="数据状态" clearable class="field-w-40" @change="handleQuery">
          <el-option v-for="dict in sys_normal_disable" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:dict:add'])">新增</el-button>
      </el-col>
      <el-col :span="1.5">
        <el-button
          type="success"
          plain
          icon="Edit"
          :disabled="single"
          @click="handleUpdate" v-if="hasPermiOr(['system:dict:edit'])"
          >修改</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['system:dict:remove'])" :title="`是否确认删除字典编码为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['system:dict:export'])"
          >导出</el-button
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
      storage-key="system:dict_data"
      :auto-scroll="false"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="dataList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="55" align="center" />
      <VirtualTableColumn width="120" label="字典编码" align="center" prop="dictCode" />
      <VirtualTableColumn width="150" label="字典标签" align="center" prop="dictLabel" show-overflow-tooltip>
        <template #default="scope">
          <span v-if="!scope.row.listClass || scope.row.listClass == 'default'">{{ scope.row.dictLabel }}</span>
          <span v-else :class="tag({ type: scope.row.listClass == 'primary' ? 'primary' : scope.row.listClass })">{{
            scope.row.dictLabel
          }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="200" label="字典键值" align="center" prop="dictValue" show-overflow-tooltip />
      <VirtualTableColumn width="110" label="字典排序" align="center" prop="dictSort" />
      <VirtualTableColumn width="110" label="状态" align="center" prop="status">
        <template #default="scope">
          <dict-tag :options="sys_normal_disable" :value="scope.row.status" />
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
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:dict:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:dict:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 添加或修改参数配置对话框 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '500px'" append-to-body>
      <el-form ref="dataRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="字典类型">
          <el-input v-model="form.dictType" :disabled="true" />
        </el-form-item>
        <el-form-item label="数据标签" prop="dictLabel">
          <el-input v-model="form.dictLabel" placeholder="请输入数据标签" />
        </el-form-item>
        <el-form-item label="数据键值" prop="dictValue">
          <el-input v-model="form.dictValue" placeholder="请输入数据键值" />
        </el-form-item>
        <el-form-item label="样式属性" prop="cssClass">
          <el-input v-model="form.cssClass" placeholder="请输入样式属性" />
        </el-form-item>
        <el-form-item label="显示排序" prop="dictSort">
          <el-input-number v-model="form.dictSort" controls-position="right" :min="0" />
        </el-form-item>
        <el-form-item label="回显样式" prop="listClass">
          <el-select v-model="form.listClass" filterable>
            <el-option
              v-for="item in listClassOptions"
              :key="item.value"
              :label="item.label + '(' + item.value + ')'"
              :value="item.value"
            ></el-option>
          </el-select>
        </el-form-item>
        <el-form-item label="状态" prop="status">
          <el-radio-group v-model="form.status">
            <el-radio v-for="dict in sys_normal_disable" :key="dict.value" :value="dict.value">{{
              dict.label
            }}</el-radio>
          </el-radio-group>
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

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Data">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import useDictStore from '@/admin/store/modules/dict.js'
import useAppStore from '@/admin/store/modules/app.js'
import * as dictData from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const props = defineProps({
  dictType: { type: String, required: true },
})

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除字典编码为"${row.dictCode}"的数据项？`, () => handleDelete(row), { width: 320 }),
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
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
// 数据标签回显样式
const listClassOptions = ref([
  { value: 'default', label: '默认' },
  { value: 'primary', label: '主要' },
  { value: 'success', label: '成功' },
  { value: 'info', label: '信息' },
  { value: 'warning', label: '警告' },
  { value: 'danger', label: '危险' },
])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:dict_data', 10),
    dictLabel: undefined,
    dictType: props.dictType,
    status: undefined,
  },
  rules: {
    dictLabel: [{ required: true, message: '数据标签不能为空', trigger: 'blur' }],
    dictValue: [{ required: true, message: '数据键值不能为空', trigger: 'blur' }],
    dictSort: [{ required: true, message: '数据顺序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询字典数据列表 */
const getList = async () => {
  loading.value = true
  const response = await dictData.listData(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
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
    dictCode: undefined,
    dictLabel: undefined,
    dictValue: undefined,
    cssClass: undefined,
    listClass: 'default',
    dictSort: 0,
    status: '0',
    remark: undefined,
  }
  proxy.resetForm('dataRef')
}
/** 搜索按钮操作 */
function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}
/** 重置按钮操作 */
function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}
/** 新增按钮操作 */
function handleAdd() {
  reset()
  open.value = true
  title.value = '添加字典数据'
  form.value.dictType = queryParams.value.dictType
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.dictCode)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
/** 修改按钮操作 */
const handleUpdate = async (row) => {
  reset()
  const dictCode = row?.dictCode ?? ids.value
  const response = await dictData.getData(dictCode)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改字典数据'
}
/** 提交按钮 */
const submitForm = () => {
  proxy.$refs['dataRef'].validate(async (valid) => {
    if (!valid) return
    if (form.value.dictCode != undefined) {
      const res = await dictData.updateData(form.value)
      if (!res) return
      useDictStore().removeDict(queryParams.value.dictType)
      modal.msgSuccess('修改成功')
    } else {
      const res = await dictData.addData(form.value)
      if (!res) return
      useDictStore().removeDict(queryParams.value.dictType)
      modal.msgSuccess('新增成功')
    }
    open.value = false
    getList()
  })
}
/** 删除按钮操作 */
const handleDelete = async (row) => {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const dictCodes = row?.dictCode ?? ids.value
  const res = await dictData.delData(dictCodes)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
  useDictStore().removeDict(queryParams.value.dictType)
}
const exportLoading = ref(false)
/** 导出按钮操作 */
function handleExport() {
  exportLoading.value = true
  proxy
    .download(
      'system/dict/data/export',
      {
        ...queryParams.value,
      },
      `dict_data_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

onBeforeUnmount(resetConfirm)
getList()
</script>
