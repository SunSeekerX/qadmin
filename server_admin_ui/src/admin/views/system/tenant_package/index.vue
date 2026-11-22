<template>
  <div class="app-container">
    <!-- 搜索栏 -->
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="套餐名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入套餐名" clearable class="field-w-40" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="套餐状态" clearable class="field-w-40">
          <el-option label="正常" value="0" />
          <el-option label="停用" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <!-- 工具栏 -->
    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:tenant:add'])">新增</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <!-- 表格 -->
    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:tenant_package"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="packageList" :height="tableMaxHeight">
      <VirtualTableColumn label="套餐编号" align="center" prop="packageId" width="100"  show-overflow-tooltip/>
      <VirtualTableColumn label="套餐名" align="center" prop="name" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: scope.row.status === '0' ? 'success' : 'danger' })">
            {{ scope.row.status === '0' ? '正常' : '停用' }}
          </span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="备注" align="center" prop="remark" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="200">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:tenant:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:tenant:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 新增/编辑弹窗 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form ref="packageRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="套餐名" prop="name">
          <el-input v-model="form.name" placeholder="请输入套餐名" />
        </el-form-item>
        <el-form-item label="状态">
          <el-radio-group v-model="form.status">
            <el-radio value="0">正常</el-radio>
            <el-radio value="1">停用</el-radio>
          </el-radio-group>
        </el-form-item>
        <el-form-item label="菜单权限">
          <el-checkbox v-model="menuExpand" @change="handleCheckedTreeExpand($event)">展开/折叠</el-checkbox>
          <el-checkbox v-model="menuNodeAll" @change="handleCheckedTreeNodeAll($event)">全选/全不选</el-checkbox>
          <el-tree
            class="tree-border"
            :data="menuOptions"
            show-checkbox
            ref="menuRef"
            node-key="id"
            empty-text="加载中，请稍候"
            :props="{ label: 'label', children: 'children' }"
          ></el-tree>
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

<script setup name="TenantPackage">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listPackage, getPackage, addPackage, updatePackage, delPackage } from '@/admin/libs/http_api.js'
import { treeselect as menuTreeselect } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除套餐"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const packageList = ref([])
const menuOptions = ref([])
const open = ref(false)
const loading = ref(true)
const total = ref(0)
const title = ref('')
const menuExpand = ref(false)
const menuNodeAll = ref(false)

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:tenant_package', 10),
    name: undefined,
    status: undefined,
  },
  rules: {
    name: [{ required: true, message: '套餐名不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await listPackage(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  packageList.value = response.data.rows
  total.value = response.data.total
}

async function getMenuTreeselect() {
  const response = await menuTreeselect()
  if (!response) return
  menuOptions.value = response.data
}

// 树节点 id 收集
function getMenuAllCheckedKeys() {
  const checkedKeys = proxy.$refs.menuRef.getCheckedKeys()
  const halfCheckedKeys = proxy.$refs.menuRef.getHalfCheckedKeys()
  return halfCheckedKeys.concat(checkedKeys)
}

function handleCheckedTreeExpand(value) {
  const treeList = menuOptions.value
  for (let i = 0; i < treeList.length; i++) {
    proxy.$refs.menuRef.store.nodesMap[treeList[i].id].expanded = value
  }
}

function handleCheckedTreeNodeAll(value) {
  proxy.$refs.menuRef.setCheckedNodes(value ? menuOptions.value : [])
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  if (proxy.$refs.menuRef !== undefined) {
    proxy.$refs.menuRef.setCheckedKeys([])
  }
  menuExpand.value = false
  menuNodeAll.value = false
  form.value = {
    packageId: undefined,
    name: undefined,
    status: '0',
    menuIds: [],
    remark: undefined,
  }
  proxy.resetForm('packageRef')
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

async function handleAdd() {
  reset()
  await getMenuTreeselect()
  open.value = true
  title.value = '新增套餐'
}

async function handleUpdate(row) {
  reset()
  await getMenuTreeselect()
  const response = await getPackage(row.packageId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改套餐'
  nextTick(() => {
    const menuIds = response.data.menuIds || []
    menuIds.forEach((id) => {
      proxy.$refs.menuRef.setChecked(id, true, false)
    })
  })
}

function submitForm() {
  proxy.$refs['packageRef'].validate(async (valid) => {
    if (!valid) return
    form.value.menuIds = getMenuAllCheckedKeys()
    if (form.value.packageId !== undefined) {
      const res = await updatePackage(form.value)
      if (!res) return
      modal.msgSuccess('修改成功')
      open.value = false
      getList()
    } else {
      const res = await addPackage(form.value)
      if (!res) return
      modal.msgSuccess('新增成功')
      open.value = false
      getList()
    }
  })
}

async function handleDelete(row) {
  const res = await delPackage(row.packageId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
