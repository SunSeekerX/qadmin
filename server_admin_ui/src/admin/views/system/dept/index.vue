<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="部门名称" prop="deptName">
        <el-input
          v-model="queryParams.deptName"
          placeholder="请输入部门名称"
          clearable
          class="field-w-40"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="部门状态" clearable class="field-w-40">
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
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:dept:add'])">新增</el-button>
      </el-col>
      <el-col :span="1.5">
        <el-button type="info" plain icon="Sort" @click="toggleExpandAll">展开/折叠</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <VirtualTable
      ref="tableRef"
      :height="tableMaxHeight"
      v-if="refreshTable"
      v-loading="loading"
      :data="deptList"
      row-key="deptId"
      :default-expand-all="isExpandAll"
      :tree-props="{ children: 'children', hasChildren: 'hasChildren' }"
    >
      <VirtualTableColumn prop="deptName" label="部门名称" width="260" show-overflow-tooltip></VirtualTableColumn>
      <VirtualTableColumn prop="orderNum" label="排序" width="80" show-overflow-tooltip></VirtualTableColumn>
      <VirtualTableColumn prop="status" label="状态" width="100" show-overflow-tooltip>
        <template #default="scope">
          <dict-tag :options="sys_normal_disable" :value="scope.row.status" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" min-width="320">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:dept:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:dept:add'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="add"><el-icon><Plus /></el-icon><span>新增</span></button>
            <button v-if="(scope.row.parentId != 0) && hasPermiOr(['system:dept:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 添加或修改部门对话框 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form ref="deptRef" :model="form" :rules="rules" label-width="auto">
        <el-row>
          <el-col :span="24" v-if="form.parentId !== 0">
            <el-form-item label="上级部门" prop="parentId">
              <el-tree-select
                v-model="form.parentId"
                filterable
                :data="deptOptions"
                :props="{ value: 'deptId', label: 'deptName', children: 'children' }"
                value-key="deptId"
                placeholder="选择上级部门"
                check-strictly
              />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="部门名称" prop="deptName">
              <el-input v-model="form.deptName" placeholder="请输入部门名称" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="显示排序" prop="orderNum">
              <el-input-number v-model="form.orderNum" controls-position="right" :min="0" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="负责人" prop="leader">
              <el-input v-model="form.leader" placeholder="请输入负责人" maxlength="20" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="联系电话" prop="phone">
              <el-input v-model="form.phone" placeholder="请输入联系电话" maxlength="11" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="邮箱" prop="email">
              <el-input v-model="form.email" placeholder="请输入邮箱" maxlength="50" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="部门状态">
              <el-radio-group v-model="form.status">
                <el-radio v-for="dict in sys_normal_disable" :key="dict.value" :value="dict.value">{{
                  dict.label
                }}</el-radio>
              </el-radio-group>
            </el-form-item>
          </el-col>
        </el-row>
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

<script setup name="Dept">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as dept from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef, 24)
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  add: (row) => handleAdd(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除名称为"${row.deptName}"的数据项?`, () => handleDelete(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const deptList = ref([])
const open = ref(false)
const loading = ref(true)
const title = ref('')
const deptOptions = ref([])
const isExpandAll = ref(true)
const refreshTable = ref(true)

const data = reactive({
  form: {},
  queryParams: {
    deptName: undefined,
    status: undefined,
  },
  rules: {
    parentId: [{ required: true, message: '上级部门不能为空', trigger: 'blur' }],
    deptName: [{ required: true, message: '部门名称不能为空', trigger: 'blur' }],
    orderNum: [{ required: true, message: '显示排序不能为空', trigger: 'blur' }],
    email: [{ type: 'email', message: '请输入正确的邮箱地址', trigger: ['blur', 'change'] }],
    phone: [{ pattern: /^1[3|4|5|6|7|8|9][0-9]\d{8}$/, message: '请输入正确的手机号码', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

/** 查询部门列表 */
const getList = async () => {
  loading.value = true
  const response = await dept.listDept(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  deptList.value = proxy.handleTree(response.data, 'deptId')
}
/** 取消按钮 */
const cancel = () => {
  open.value = false
  reset()
}
/** 表单重置 */
const reset = () => {
  form.value = {
    deptId: undefined,
    parentId: undefined,
    deptName: undefined,
    orderNum: 0,
    leader: undefined,
    phone: undefined,
    email: undefined,
    status: '0',
  }
  proxy.resetForm('deptRef')
}
/** 搜索按钮操作 */
const handleQuery = () => {
  getList()
}
/** 重置按钮操作 */
const resetQuery = () => {
  proxy.resetForm('queryRef')
  handleQuery()
}
/** 新增按钮操作 */
const handleAdd = async (row) => {
  reset()
  const response = await dept.listDept()
  if (response) {
    deptOptions.value = proxy.handleTree(response.data, 'deptId')
  }
  if (row != undefined) {
    form.value.parentId = row.deptId
  }
  open.value = true
  title.value = '添加部门'
}
/** 展开/折叠操作 */
const toggleExpandAll = () => {
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  refreshTable.value = false
  isExpandAll.value = !isExpandAll.value
  nextTick(() => {
    refreshTable.value = true
  })
}
/** 修改按钮操作 */
const handleUpdate = async (row) => {
  reset()
  const excludeResponse = await dept.listDeptExcludeChild(row.deptId)
  if (excludeResponse) {
    deptOptions.value = proxy.handleTree(excludeResponse.data, 'deptId')
  }
  const response = await dept.getDept(row.deptId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改部门'
}
/** 提交按钮 */
const submitForm = () => {
  proxy.$refs['deptRef'].validate(async (valid) => {
    if (!valid) return
    if (form.value.deptId != undefined) {
      const res = await dept.updateDept(form.value)
      if (!res) return
      modal.msgSuccess('修改成功')
    } else {
      const res = await dept.addDept(form.value)
      if (!res) return
      modal.msgSuccess('新增成功')
    }
    open.value = false
    getList()
  })
}
/** 删除按钮操作 */
const handleDelete = async (row) => {
  const res = await dept.delDept(row.deptId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
