<template>
  <div class="app-container relative flex flex-col gap-2 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      quick-label="状态"
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      :disabled="loading"
      @quick-change="onStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.menuName"
        placeholder="菜单名称"
        aria-label="菜单名称"
        clearable
        class="!w-[190px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <template #actions>
        <el-button type="primary" native-type="submit" icon="Search" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
        <el-button v-if="hasPermiOr(['system:menu:add'])" type="primary" plain icon="Plus" @click="handleAdd()">新增</el-button>
        <el-button plain icon="Sort" @click="toggleExpandAll">{{ isExpandAll ? '全部折叠' : '全部展开' }}</el-button>
      </template>
    </AdminFilterBar>

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        v-if="refreshTable"
        ref="tableRef"
        v-loading="loading"
        :data="menuList"
        :height="isMobile ? '80dvh' : '100%'"
        row-key="menuId"
        :default-expand-all="isExpandAll"
        :tree-props="{ children: 'children', hasChildren: 'hasChildren' }"
      >
        <VirtualTableColumn
          prop="menuName"
          label="菜单名称"
          min-width="180"
        >
          <template #default="{ row }">
            <div class="flex flex-1 min-w-0 items-center gap-1.5">
              <MenuIcon :icon-class="row.icon" class="shrink-0" />
              <InlineText
                :row="row"
                field="menuName"
                label="菜单名称"
                placeholder="未命名菜单"
                text-class="font-medium"
                class="flex-1 min-w-0"
                required
                :disabled="!canEditMenu()"
                :save="(value) => saveMenuField(row, { menuName: value })"
              />
              <span :class="tag({ type: getMenuTypeMeta(row.menuType).tag })" class="shrink-0">{{ getMenuTypeMeta(row.menuType).label }}</span>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="orderNum" label="排序" width="124" sortable>
          <template #default="{ row }">
            <InlineNumber
              :row="row"
              field="orderNum"
              label="排序"
              :min="0"
              :disabled="!canEditMenu()"
              :save="(value) => saveMenuField(row, { orderNum: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="path" label="路由地址 / 参数" min-width="120" class-name="table-single-line">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <InlineText
                :row="row"
                field="path"
                label="路由地址"
                :placeholder="row.menuType === 'F' ? '不适用' : '未配置'"
                mono
                class="max-w-full"
                :disabled="row.menuType === 'F' || !canEditMenu()"
                :save="(value) => saveMenuField(row, { path: value })"
              />
              <div v-if="row.menuType === 'C' && row.query" class="flex items-center gap-1 text-[var(--el-text-color-secondary)] max-w-full">
                <span class="shrink-0">参数</span>
                <CopyText :value="row.query" nowrap class="font-mono min-w-0" />
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="component" label="组件路径 / 权限标识" min-width="150" class-name="table-single-line">
          <template #default="{ row }">
            <div v-if="row.component || row.menuType === 'C' || row.perms || row.menuType !== 'M'" class="flex flex-col items-start gap-0.5 py-0.5 min-w-0">
              <div v-if="row.component || row.menuType === 'C'" class="flex items-center gap-1 max-w-full">
                <span class="shrink-0 text-[var(--el-text-color-secondary)]">组件</span>
                <CopyText :value="row.component" placeholder="未配置" nowrap class="font-mono min-w-0" />
              </div>
              <div v-if="row.perms || row.menuType !== 'M'" class="flex items-center gap-1 max-w-full">
                <span class="shrink-0 text-[var(--el-text-color-secondary)]">权限</span>
                <InlineText
                  :row="row"
                  field="perms"
                  label="权限标识"
                  placeholder="未配置"
                  mono
                  :maxlength="100"
                  class="min-w-0"
                  :disabled="row.menuType === 'M' || !canEditMenu()"
                  :save="(value) => saveMenuField(row, { perms: value })"
                />
              </div>
            </div>
            <span v-else class="text-t-muted">-</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="status" label="状态 / 属性" width="132" class-name="table-single-line">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-1 py-0.5">
              <div class="flex flex-wrap items-center gap-1">
                <AdminStatusDot
                  :type="row.status === '0' ? 'success' : 'danger'"
                  :label="dictLabel(sys_normal_disable, row.status, row.status === '0' ? '正常' : '停用')"
                  :pulse="row.status === '0'"
                />
                <span v-if="row.menuType !== 'F'" :class="tag({ type: row.visible === '0' ? 'info' : 'warning' })">
                  {{ dictLabel(sys_show_hide, row.visible, row.visible === '0' ? '显示' : '隐藏') }}
                </span>
              </div>
              <div v-if="(row.menuType !== 'F' && row.isFrame == 0) || row.menuType === 'C'" class="flex flex-wrap items-center gap-1">
                <span v-if="row.menuType !== 'F' && row.isFrame == 0" :class="tag({ type: 'success' })">外链</span>
                <span v-if="row.menuType === 'C'" :class="tag({ type: row.isCache == 0 ? 'success' : 'info' })">{{ row.isCache == 0 ? '缓存' : '不缓存' }}</span>
              </div>
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="createTime" label="创建时间" align="left" :width="timeColumnWidth" class-name="audit-date-time" sortable>
          <template #default="{ row }">
            <CopyText :value="row.createTime ? formatDateTime(row.createTime) : ''" :copy-value="row.createTime" placeholder="未记录" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" min-width="210" :fixed="isMobile ? false : 'right'">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:menu:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:menu:add'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="add"><el-icon><Plus /></el-icon><span>新增</span></button>
              <button v-if="hasPermiOr(['system:menu:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改菜单对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(760px, calc(100vw - 24px))"
      append-to-body
      align-center
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="menuRef" v-config-diff="menuFormDiff" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="上级菜单" class="admin-form-span-2" data-config-key="parentId">
            <el-tree-select
              v-model="form.parentId"
              class="!w-full"
              filterable
              :data="menuOptions"
              :props="{ value: 'menuId', label: 'menuName', children: 'children' }"
              value-key="menuId"
              placeholder="选择上级菜单"
              check-strictly
            />
          </el-form-item>
          <el-form-item label="菜单类型" prop="menuType" class="admin-form-span-2" data-config-key="menuType">
            <el-radio-group v-model="form.menuType">
              <el-radio value="M">目录</el-radio>
              <el-radio value="C">菜单</el-radio>
              <el-radio value="F">按钮</el-radio>
            </el-radio-group>
          </el-form-item>
          <el-form-item v-if="form.menuType != 'F'" label="菜单图标" prop="icon" class="admin-form-span-2" data-config-key="icon">
            <el-input v-model="form.icon" placeholder="点击选择图标" readonly @click="openIconSelect">
              <template #prefix>
                <span v-if="form.icon" class="el-input__icon inline-flex items-center text-[16px] w-4 h-8">
                  <menu-icon :icon-class="form.icon" />
                </span>
                <el-icon v-else class="w-4 h-8"><search /></el-icon>
              </template>
            </el-input>
            <icon-select ref="iconSelectRef" @selected="selected" :active-icon="form.icon" />
          </el-form-item>
          <el-form-item label="菜单名称" prop="menuName">
            <el-input v-model="form.menuName" placeholder="请输入菜单名称" />
          </el-form-item>
          <el-form-item label="显示排序" prop="orderNum" data-config-key="orderNum">
            <el-input-number v-model="form.orderNum" controls-position="right" :min="0" class="!w-full" />
          </el-form-item>
          <el-form-item v-if="form.menuType != 'F'" prop="path" data-config-key="path">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="访问的路由地址，如：`user`，如外网地址需内链访问则以`http(s)://`开头" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                路由地址
              </span>
            </template>
            <el-input v-model="form.path" placeholder="请输入路由地址" />
          </el-form-item>
          <el-form-item v-if="form.menuType != 'F'" data-config-key="isFrame">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="选择是外链则路由地址需要以`http(s)://`开头" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                是否外链
              </span>
            </template>
            <el-switch v-model="form.isFrame" active-value="0" inactive-value="1" active-text="是" inactive-text="否" />
          </el-form-item>
          <el-form-item v-if="form.menuType == 'C'" prop="component" data-config-key="component">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="访问的组件路径，如：`system/user/index`，默认在`views`目录下" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                组件路径
              </span>
            </template>
            <el-input v-model="form.component" placeholder="请输入组件路径" />
          </el-form-item>
          <el-form-item v-if="form.menuType != 'M'" data-config-key="perms">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="控制器中定义的权限字符，如：@PreAuthorize(`@ss.hasPermi('system:user:list')`)" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                权限字符
              </span>
            </template>
            <el-input v-model="form.perms" placeholder="请输入权限标识" maxlength="100" />
          </el-form-item>
          <el-form-item v-if="form.menuType == 'C'" data-config-key="query">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content='访问路由的默认传递参数，如：`{"id": 1, "name": "ry"}`' placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                路由参数
              </span>
            </template>
            <el-input v-model="form.query" placeholder="请输入路由参数" maxlength="255" />
          </el-form-item>
          <el-form-item v-if="form.menuType == 'C'" data-config-key="isCache">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="选择是则会被`keep-alive`缓存，需要匹配组件的`name`和地址保持一致" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                是否缓存
              </span>
            </template>
            <el-switch v-model="form.isCache" active-value="0" inactive-value="1" active-text="缓存" inactive-text="不缓存" />
          </el-form-item>
          <el-form-item v-if="form.menuType != 'F'" data-config-key="visible">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="选择隐藏则路由将不会出现在侧边栏，但仍然可以访问" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                显示状态
              </span>
            </template>
            <el-switch v-model="form.visible" active-value="0" inactive-value="1" active-text="显示" inactive-text="隐藏" />
          </el-form-item>
          <el-form-item v-if="form.menuType != 'F'" data-config-key="status">
            <template #label>
              <span class="inline-flex items-center gap-1">
                <el-tooltip content="选择停用则路由将不会出现在侧边栏，也不能被访问" placement="top">
                  <el-icon><question-filled /></el-icon>
                </el-tooltip>
                菜单状态
              </span>
            </template>
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
        </div>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="submitting" @click="submitForm">确 定</el-button>
          <el-button :disabled="submitting" @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Menu">
import { computed, getCurrentInstance, nextTick, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import IconSelect from '@/admin/components/IconSelect/index.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import MenuIcon from '@/admin/components/MenuIcon/index.vue'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as systemMenu from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditMenu = () => hasPermiOr(['system:menu:edit'])

const { proxy } = getCurrentInstance()
const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const { sys_show_hide, sys_normal_disable } = proxy.useDict('sys_show_hide', 'sys_normal_disable')

const dictLabel = (options, value, fallback) => options?.find((item) => String(item.value) === String(value))?.label ?? fallback
const statusQuickOptions = computed(() => [
  { label: '全部', value: '' },
  ...(sys_normal_disable.value.length
    ? sys_normal_disable.value.map((item) => ({ label: item.label, value: item.value, dot: item.value === '0' ? 'success' : 'danger' }))
    : [{ label: '正常', value: '0', dot: 'success' }, { label: '停用', value: '1', dot: 'danger' }]),
])

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, tag, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  add: (row) => handleAdd(row),
  delete: (row, el) => openConfirm(el, `是否确认删除名称为"${row.menuName}"的数据项?`, () => handleDelete(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const menuList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const title = ref('')
const menuOptions = ref([])
const isExpandAll = ref(false)
const refreshTable = ref(true)
const iconSelectRef = ref(null)

const data = reactive({
  form: {},
  queryParams: {
    menuName: undefined,
    status: undefined,
  },
  rules: {
    menuName: [{ required: true, message: '菜单名称不能为空', trigger: 'blur' }],
    orderNum: [{ required: true, message: '菜单顺序不能为空', trigger: 'blur' }],
    path: [{ required: true, message: '路由地址不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)
const menuFormDefaults = {
  parentId: 0,
  icon: undefined,
  menuType: 'M',
  orderNum: undefined,
  path: undefined,
  component: undefined,
  perms: undefined,
  query: undefined,
  isFrame: '1',
  isCache: '0',
  visible: '0',
  status: '0',
}
const menuFormDiff = useConfigDiff(form, menuFormDefaults, {
  ignore: ['id', 'menuId', 'menuName', 'remark'],
  enabled: open,
  isModifiedByKey: {
    orderNum: (cur) => cur !== undefined && cur !== null && cur !== '' && Number(cur) !== 0,
  },
})

const saveMenuField = (row, patch) => queueEntitySave(`system:menu:${row.menuId}`, async (assertContext) => {
  const res = await systemMenu.getMenu(row.menuId)
  assertContext()
  if (!res?.data) return false
  return systemMenu.updateMenu({ ...res.data, ...patch })
})

const menuTypeMeta = { M: { label: '目录', tag: 'warning' }, C: { label: '菜单', tag: 'primary' }, F: { label: '按钮', tag: 'info' } }
const getMenuTypeMeta = (type) => menuTypeMeta[type] ?? { label: type ?? '未知', tag: 'info' }

const getList = async () => {
  loading.value = true
  const response = await systemMenu.listMenu(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  menuList.value = proxy.handleTree(response.data, 'menuId')
}

const getTreeselect = async () => {
  menuOptions.value = []
  const response = await systemMenu.listMenu()
  if (!response) return
  const menu = { menuId: 0, menuName: '主类目', children: [] }
  menu.children = proxy.handleTree(response.data, 'menuId')
  menuOptions.value.push(menu)
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    menuId: undefined,
    parentId: 0,
    menuName: undefined,
    icon: undefined,
    menuType: 'M',
    orderNum: undefined,
    isFrame: '1',
    isCache: '0',
    visible: '0',
    status: '0',
  }
  proxy.resetForm('menuRef')
}

const openIconSelect = () => {
  if (submitting.value) return
  iconSelectRef.value.open()
}

const selected = (name) => {
  if (submitting.value) return
  form.value.icon = name
}

const handleQuery = () => getList()

const onStatusQuickChange = (value) => {
  queryParams.value.status = value || undefined
  handleQuery()
}

const resetQuery = () => {
  queryParams.value.menuName = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleAdd = async (row) => {
  reset()
  await getTreeselect()
  form.value.parentId = row?.menuId || 0
  open.value = true
  title.value = '添加菜单'
}

const toggleExpandAll = () => {
  resetConfirm()
  refreshTable.value = false
  isExpandAll.value = !isExpandAll.value
  nextTick(() => {
    refreshTable.value = true
  })
}

const handleUpdate = async (row) => {
  reset()
  await getTreeselect()
  const response = await systemMenu.getMenu(row.menuId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改菜单'
}

const submitForm = () => {
  proxy.$refs.menuRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.menuId != undefined) {
        const res = await systemMenu.updateMenu(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await systemMenu.addMenu(form.value)
        if (!res) return
        modal.msgSuccess('新增成功')
      }
      open.value = false
      getList()
    } finally {
      submitting.value = false
    }
  })
}

const handleDelete = async (row) => {
  const res = await systemMenu.delMenu(row.menuId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

onBeforeUnmount(resetConfirm)
getList()
</script>
