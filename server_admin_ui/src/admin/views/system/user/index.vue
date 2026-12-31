<template>
  <div class="app-container relative flex flex-col md:flex-row gap-3 md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <!-- 左侧部门树 -->
    <section class="w-full md:w-fit md:min-w-[200px] md:max-w-[300px] shrink-0 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-2.5 flex flex-col gap-2 md:h-full md:min-h-0">
      <div class="flex items-center justify-between gap-2">
        <span class="font-medium text-[var(--el-text-color-primary)]">部门筛选</span>
        <el-button v-if="queryParams.deptId != null" link type="primary" @click="clearDeptFilter">全部部门</el-button>
      </div>
      <el-input
        v-model="deptName"
        placeholder="搜索部门名称"
        clearable
        prefix-icon="Search"
      />
      <div class="min-h-0 flex-1 overflow-auto max-h-[220px] md:max-h-none">
        <el-tree
          ref="deptTreeRef"
          :data="deptOptions"
          :props="{ label: 'label', children: 'children' }"
          :expand-on-click-node="false"
          :filter-node-method="filterNode"
          node-key="id"
          highlight-current
          default-expand-all
          @node-click="handleNodeClick"
        />
      </div>
    </section>

    <!-- 右侧用户列表 -->
    <div class="flex-1 min-w-0 md:min-h-0 flex flex-col gap-2">
      <AdminFilterBar
        :quick-options="statusQuickOptions"
        :quick-value="queryParams.status ?? ''"
        quick-label="状态"
        :disabled="loading"
        @quick-change="handleStatusQuickChange"
        @submit="handleQuery"
      >
        <template #headerRight>
          <el-button v-if="hasPermiOr(['system:user:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:user:import'])" type="info" plain icon="Upload" @click="handleImport">导入</el-button>
          <el-button v-if="hasPermiOr(['system:user:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
          <right-toolbar :columns="columns" @queryTable="getList" />
        </template>

        <el-input
          v-model="queryParams.userName"
          placeholder="用户名称"
          aria-label="用户名称"
          clearable
          class="!w-[170px] max-w-full"
          @keyup.enter="handleQuery"
          @clear="handleQuery"
        />
        <el-input
          v-model="queryParams.phonenumber"
          placeholder="手机号码"
          aria-label="手机号码"
          clearable
          class="!w-[170px] max-w-full"
          @keyup.enter="handleQuery"
          @clear="handleQuery"
        />
        <el-date-picker
          v-model="dateRange"
          value-format="YYYY-MM-DD HH:mm:ss"
          type="daterange"
          :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
          range-separator="-"
          start-placeholder="创建起"
          end-placeholder="创建止"
          @change="handleQuery"
        />

        <template #actions>
          <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
          <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        </template>
      </AdminFilterBar>

      <!-- 常驻批量操作栏 -->
      <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
        <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
        <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
        <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
        <el-button
          v-if="hasPermiOr(['system:user:edit'])"
          type="success"
          plain
          icon="Edit"
          :disabled="single || loading"
          @click="handleUpdate()"
        >修改</el-button>
        <el-popconfirm v-if="hasPermiOr(['system:user:remove'])" :title="`是否确认删除用户编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
          </template>
        </el-popconfirm>
      </div>

      <el-alert v-if="listError" :title="listError" type="error" :closable="false" class="shrink-0">
        <template #default>
          <div class="mt-1">
            <el-button type="primary" link :disabled="loading" @click="getList">重新加载</el-button>
          </div>
        </template>
      </el-alert>

      <pagination
        v-show="total > 0"
        class="shrink-0"
        :total="total"
        v-model:page="queryParams.pageNum"
        v-model:limit="queryParams.pageSize"
        storage-key="system:user"
        :auto-scroll="false"
        @pagination="getList"
      />

      <div class="md:flex-1 md:min-h-0">
        <VirtualTable
          ref="tableRef"
          v-loading="loading"
          :data="userList"
          row-key="userId"
          :height="isMobile ? '80dvh' : '100%'"
          @selection-change="handleSelectionChange"
        >
          <VirtualTableColumn type="selection" width="48" align="center" />
          <VirtualTableColumn v-if="columns[0].visible" key="account" label="用户账号 / 昵称" prop="userName" min-width="195">
            <template #default="{ row }">
              <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
                <div class="flex flex-wrap items-center gap-1.5 min-w-0">
                  <CopyText :value="row.userName" class="font-mono font-medium text-[var(--el-text-color-primary)]" />
                  <CopyText :value="`#${row.userId}`" :copy-value="row.userId" class="font-mono tabular-nums text-[var(--el-text-color-secondary)]" />
                </div>
                <InlineText
                  :row="row"
                  field="nickName"
                  label="用户昵称"
                  placeholder="未设置昵称"
                  text-class="text-[var(--el-text-color-secondary)]"
                  :maxlength="30"
                  required
                  :disabled="!canEditUser(row)"
                  :save="(value) => saveUserField(row, { nickName: value })"
                />
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn v-if="columns[1].visible" key="contact" label="部门 / 手机号" prop="dept.deptName" min-width="195">
            <template #default="{ row }">
              <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
                <InlineSelect
                  :model-value="Object.hasOwn(deptDrafts, row.userId) ? deptDrafts[row.userId] : (currentDeptId(row))"
                  :options="flatDeptOptions"
                  :disabled="!canEditUser(row)"
                  :loading="!!deptSaving[row.userId]"
                  placeholder="未分配部门"
                  aria-label="归属部门"
                  filterable
                  class="w-full min-w-0"
                  @change="(value) => saveUserDept(row, value)"
                >
                  <template #label="{ label }">
                    <span>{{ Object.hasOwn(deptDrafts, row.userId) ? label : row.dept?.deptName || label || '未分配部门' }}</span>
                  </template>
                </InlineSelect>
                <div v-if="deptErrors[row.userId]" class="flex flex-col gap-1 text-[var(--el-color-danger)]" role="status">
                  <span>未保存：{{ deptErrors[row.userId] }}</span>
                  <div class="flex flex-wrap gap-1 [&_.el-button+_.el-button]:!ml-0">
                    <el-button plain type="primary" :disabled="Boolean(deptSaving[row.userId])" @click="saveUserDept(row, deptDrafts[row.userId])">重试</el-button>
                    <el-button plain :disabled="Boolean(deptSaving[row.userId])" @click="discardUserDept(row)">取消</el-button>
                  </div>
                </div>
                <InlineText
                  :row="row"
                  field="phonenumber"
                  label="手机号码"
                  placeholder="未填写手机号"
                  text-class="text-[var(--el-text-color-secondary)]"
                  mono
                  :maxlength="11"
                  :pattern="PHONE_PATTERN"
                  pattern-message="请输入正确的手机号码"
                  :disabled="!canEditUser(row)"
                  :save="(value) => saveUserField(row, { phonenumber: value })"
                />
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn v-if="columns[2].visible" key="status" label="状态" align="center" width="84">
            <template #default="scope">
              <el-switch
                v-model="scope.row.status"
                active-value="0"
                inactive-value="1"
                :disabled="!canEditUser(scope.row)"
                aria-label="状态"
                @click.stop
                @change="handleStatusChange(scope.row)"
              />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn v-if="columns[3].visible" key="createTime" label="创建时间" align="center" prop="createTime" :width="timeColumnWidth">
            <template #default="scope">
              <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn min-width="240" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
            <template #default="scope">
              <div class="table-action-stack" @click="onActionClick($event, scope.row)">
                <div v-if="!isProtectedUser(scope.row) && hasPermiOr(['system:user:edit', 'system:user:remove', 'system:user:resetPwd'])" class="table-action-row">
                  <button v-if="hasPermiOr(['system:user:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
                  <button v-if="hasPermiOr(['system:user:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
                  <button v-if="hasPermiOr(['system:user:resetPwd'])" type="button" :class="btn({ plain: true, type: 'info' })" data-act="resetPwd"><el-icon><Key /></el-icon><span>重置密码</span></button>
                </div>
                <div v-if="!isProtectedUser(scope.row) && hasPermiOr(['system:user:edit'])" class="table-action-row">
                  <button type="button" :class="btn({ plain: true, type: 'info' })" data-act="authRole"><el-icon><CircleCheck /></el-icon><span>分配角色</span></button>
                </div>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
    </div>

    <!-- 添加或修改用户配置对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(720px, calc(100vw - 24px))"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="userRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="用户昵称" prop="nickName">
            <el-input v-model="form.nickName" placeholder="请输入用户昵称" maxlength="30" />
          </el-form-item>
          <el-form-item label="归属部门" prop="deptId">
            <el-tree-select
              v-model="form.deptId"
              class="w-full"
              filterable
              :data="deptOptions"
              :props="{ value: 'id', label: 'label', children: 'children' }"
              value-key="id"
              placeholder="请选择归属部门"
              check-strictly
            />
          </el-form-item>
          <el-form-item label="手机号码" prop="phonenumber">
            <el-input v-model="form.phonenumber" placeholder="请输入手机号码" maxlength="11" />
          </el-form-item>
          <el-form-item label="邮箱" prop="email">
            <el-input v-model="form.email" placeholder="请输入邮箱" maxlength="50" />
          </el-form-item>
          <el-form-item v-if="form.userId == undefined" label="用户名称" prop="userName">
            <el-input v-model="form.userName" placeholder="请输入用户名称" maxlength="30" />
          </el-form-item>
          <el-form-item v-if="form.userId == undefined" label="用户密码" prop="password">
            <el-input
              v-model="form.password"
              placeholder="请输入用户密码"
              type="password"
              maxlength="20"
              show-password
            />
          </el-form-item>
          <el-form-item label="用户性别">
            <el-select v-model="form.sex" placeholder="请选择" class="w-full">
              <el-option
                v-for="dict in sys_user_sex"
                :key="dict.value"
                :label="dict.label"
                :value="dict.value"
              />
            </el-select>
          </el-form-item>
          <el-form-item label="状态">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
          <el-form-item label="岗位">
            <el-select v-model="form.postIds" multiple filterable placeholder="搜索并选择岗位" class="w-full">
              <el-option
                v-for="item in postOptions"
                :key="item.postId"
                :label="item.postName"
                :value="item.postId"
                :disabled="item.status == 1"
              />
            </el-select>
          </el-form-item>
          <el-form-item label="角色">
            <el-select v-model="form.roleIds" multiple filterable placeholder="搜索并选择角色" class="w-full">
              <el-option
                v-for="item in roleOptions"
                :key="item.roleId"
                :label="item.roleName"
                :value="item.roleId"
                :disabled="item.status == 1"
              />
            </el-select>
          </el-form-item>
          <el-form-item label="备注" class="admin-form-span-2">
            <el-input v-model="form.remark" type="textarea" :rows="2" placeholder="请输入内容" />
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

    <!-- 用户导入对话框 -->
    <el-dialog :title="upload.title" v-model="upload.open" width="min(480px, calc(100vw - 24px))" align-center append-to-body :close-on-click-modal="false" :close-on-press-escape="!upload.isUploading" :show-close="!upload.isUploading">
      <el-upload
        ref="uploadRef"
        :limit="1"
        accept=".xlsx, .xls"
        :headers="upload.headers"
        :action="uploadImportUrl + '?updateSupport=' + upload.updateSupport"
        :disabled="upload.isUploading"
        :on-progress="handleFileUploadProgress"
        :on-success="handleFileSuccess"
        :auto-upload="false"
        drag
      >
        <el-icon class="el-icon--upload"><upload-filled /></el-icon>
        <div class="el-upload__text">将文件拖到此处，或<em>点击上传</em></div>
        <template #tip>
          <div class="mt-3 flex flex-col items-center gap-2 text-center">
            <el-checkbox v-model="upload.updateSupport" :true-value="1" :false-value="0">是否更新已经存在的用户数据</el-checkbox>
            <div class="flex flex-wrap items-center justify-center gap-2 text-[var(--el-text-color-secondary)]">
              <span>仅允许导入 xls、xlsx 格式文件</span>
              <el-button type="primary" plain :loading="templateLoading" @click="importTemplate">下载模板</el-button>
            </div>
          </div>
        </template>
      </el-upload>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="upload.isUploading" @click="submitFileForm">确 定</el-button>
          <el-button :disabled="upload.isUploading" @click="upload.open = false">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 分配角色含表格弹窗 -->
    <el-dialog
      v-model="assignmentOpen"
      title="分配角色"
      width="min(1360px, calc(100vw - 48px))"
      class="admin-dialog-table"
      align-center
      append-to-body
      destroy-on-close
      :close-on-click-modal="!assignmentBusy"
      :close-on-press-escape="!assignmentBusy"
      :show-close="!assignmentBusy"
    >
      <UserRolesPanel v-if="assignmentOpen && assignmentUserId != null" :user-id="assignmentUserId" @busy="assignmentBusy = $event" @cancel="assignmentOpen = false" @saved="assignmentSaved" />
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="User">
import { computed, getCurrentInstance, onBeforeUnmount, reactive, ref, toRefs, watch } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineSelect from '@/admin/components/inline_select.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import { createLatestRequestRunner } from '@/admin/libs/latest_request.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { getToken } from '@/admin/libs/auth.js'
import * as user from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import UserRolesPanel from './user_roles_panel.vue'

const PHONE_PATTERN = /^$|^1[3-9]\d{9}$/
const isProtectedUser = (row) => Number(row?.userId) === 1
const canEditUser = (row) => !isProtectedUser(row) && hasPermiOr(['system:user:edit'])

const { proxy } = getCurrentInstance()
const { sys_user_sex } = proxy.useDict('sys_user_sex')
const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const assignmentOpen = ref(false)
const assignmentBusy = ref(false)
const assignmentUserId = ref(null)
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'warning' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  resetPwd: (row) => handleResetPwd(row),
  authRole: (row) => handleAuthRole(row),
  delete: (row, el) => openConfirm(el, `是否确认删除用户编号为"${row.userId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const userList = ref([])
const open = ref(false)
const loading = ref(true)
const listError = ref('')
const listRunner = createLatestRequestRunner()
const submitting = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')
const dateRange = ref([])
const deptName = ref('')
const deptOptions = ref(undefined)
const initPassword = ref(undefined)
const postOptions = ref([])
const roleOptions = ref([])

const upload = reactive({
  open: false,
  title: '',
  isUploading: false,
  updateSupport: 0,
  headers: { Authorization: 'Bearer ' + getToken() },
})
const uploadImportUrl = computed(() => getBaseApi() + '/system/user/importData')

const columns = ref([
  { key: 0, label: '用户账号 / 昵称', visible: true },
  { key: 1, label: '部门 / 手机号', visible: true },
  { key: 2, label: '状态', visible: true },
  { key: 3, label: '创建时间', visible: true },
])

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:user', 10),
    userName: undefined,
    phonenumber: undefined,
    status: undefined,
    deptId: undefined,
  },
  rules: {
    userName: [
      { required: true, message: '用户名称不能为空', trigger: 'blur' },
      { min: 2, max: 20, message: '用户名称长度必须介于 2 和 20 之间', trigger: 'blur' },
    ],
    nickName: [{ required: true, message: '用户昵称不能为空', trigger: 'blur' }],
    password: [
      { required: true, message: '用户密码不能为空', trigger: 'blur' },
      { min: 5, max: 20, message: '用户密码长度必须介于 5 和 20 之间', trigger: 'blur' },
    ],
    email: [{ type: 'email', message: '请输入正确的邮箱地址', trigger: ['blur', 'change'] }],
    phonenumber: [{ pattern: /^1[3|4|5|6|7|8|9][0-9]\d{8}$/, message: '请输入正确的手机号码', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const filterNode = (value, nodeData) => {
  if (!value) return true
  return nodeData.label.indexOf(value) !== -1
}

watch(deptName, (val) => {
  proxy.$refs.deptTreeRef?.filter(val)
})

const getDeptTree = async () => {
  const response = await user.userDeptTreeSelect()
  if (!response) return
  deptOptions.value = response.data
}

const getList = () =>
  listRunner.run(
    (signal) => user.listUser(proxy.addDateRange(queryParams.value, dateRange.value), { signal }),
    {
      onStart: () => {
        loading.value = true
        listError.value = ''
      },
      onSuccess: (res) => {
        resetConfirm()
        userList.value = res.data.rows
        total.value = res.data.total
      },
      onError: () => {
        resetConfirm()
        clearSelection()
        userList.value = []
        total.value = 0
        listError.value = '用户列表加载失败，未展示当前条件结果，请重试'
      },
      onFinish: () => {
        loading.value = false
      },
    },
  )

const handleNodeClick = (nodeData) => {
  clearSelection()
  queryParams.value.deptId = nodeData.id
  handleQuery()
}

const clearDeptFilter = () => {
  clearSelection()
  queryParams.value.deptId = undefined
  proxy.$refs.deptTreeRef?.setCurrentKey(null)
  handleQuery()
}

const handleStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const resetQuery = () => {
  dateRange.value = []
  queryParams.value.userName = undefined
  queryParams.value.phonenumber = undefined
  queryParams.value.status = undefined
  queryParams.value.deptId = undefined
  proxy.$refs.deptTreeRef?.setCurrentKey(null)
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.userId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleDelete = async (row) => {
  const userIds = row?.userId ?? ids.value
  const res = await user.delUser(userIds)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

const exportLoading = ref(false)
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'system/user/export',
      {
        ...queryParams.value,
      },
      `user_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

const deptSaving = reactive({})

const flatDeptOptions = computed(() => {
  const options = []
  const visit = (nodes, depth = 0) => {
    for (const node of nodes || []) {
      const id = Number(node.id)
      options.push({
        value: id,
        label: depth ? `${'　'.repeat(depth)}${node.label}` : node.label,
        rawLabel: node.label,
      })
      if (node.children?.length) visit(node.children, depth + 1)
    }
  }
  visit(deptOptions.value)
  return options
})

const deptNameMap = computed(() => new Map(flatDeptOptions.value.map((option) => [option.value, option.rawLabel])))
const currentDeptId = (row) => {
  const id = row.deptId ?? row.dept?.deptId
  return id == null || id === '' ? undefined : Number(id)
}
const deptNameOf = (row, value) => (value != null ? deptNameMap.value.get(value) : undefined) ?? row.dept?.deptName ?? ''

const saveUserField = (row, patch) => queueEntitySave(`system:user:${row.userId}`, async (assertContext) => {
  if (isProtectedUser(row)) return false
  const res = await user.getUser(row.userId, { returnErrorBody: true, silent: true })
  assertContext()
  const detail = res?.data?.user ?? res?.data?.data
  if (!detail) return res?.code && res.code !== 200 ? res : false
  return user.updateUser({
    ...detail,
    postIds: res.data.postIds ?? [],
    roleIds: res.data.roleIds ?? [],
    password: '',
    ...patch,
  }, { returnErrorBody: true, silent: true })
})

const deptDrafts = ref({})
const deptErrors = ref({})
const discardUserDept = (row) => {
  delete deptDrafts.value[row.userId]
  delete deptErrors.value[row.userId]
}
const saveUserDept = async (row, value) => {
  if (!canEditUser(row) || deptSaving[row.userId]) return
  const nextDeptId = value === '' || value == null ? null : Number(value)
  const currentDeptId = row.deptId ?? row.dept?.deptId ?? null
  if ((currentDeptId == null ? null : Number(currentDeptId)) === nextDeptId) {
    discardUserDept(row)
    return
  }
  deptDrafts.value[row.userId] = nextDeptId
  delete deptErrors.value[row.userId]
  deptSaving[row.userId] = true
  try {
    const res = await saveUserField(row, { deptId: nextDeptId })
    if (!res || (typeof res === 'object' && res.code !== undefined && res.code !== 200)) {
      deptErrors.value[row.userId] = res?.msg || '归属部门保存失败，请重试'
      return
    }
    const option = flatDeptOptions.value.find((item) => Number(item.value) === nextDeptId)
    row.deptId = nextDeptId
    row.dept = nextDeptId == null ? null : { ...(row.dept || {}), deptId: nextDeptId, deptName: option?.rawLabel || '' }
    discardUserDept(row)
    modal.msgSuccess('已保存')
  } catch (cause) {
    console.error('[User] 归属部门保存失败', cause)
    deptErrors.value[row.userId] = cause?.message || '归属部门保存失败，请重试'
  } finally {
    delete deptSaving[row.userId]
  }
}

const handleStatusChange = async (row) => {
  if (!canEditUser(row)) {
    row.status = row.status === '0' ? '1' : '0'
    return
  }
  const nextStatus = row.status
  const text = nextStatus === '0' ? '启用' : '停用'
  try { await modal.confirm('确认要"' + text + '""' + row.userName + '"用户吗?') } catch { row.status = row.status === '0' ? '1' : '0'; return }
  const res = await queueEntitySave(`system:user:${row.userId}`, () => user.changeUserStatus(row.userId, nextStatus))
  if (!res) { row.status = row.status === '0' ? '1' : '0'; return }
  modal.msgSuccess(text + '成功')
}

const handleAuthRole = (row) => {
  assignmentUserId.value = row.userId
  assignmentBusy.value = false
  assignmentOpen.value = true
}

const assignmentSaved = async () => {
  assignmentBusy.value = false
  assignmentOpen.value = false
  await getList()
}

const handleResetPwd = async (row) => {
  let value
  try {
    const result = await proxy.$prompt('请输入"' + row.userName + '"的新密码', '提示', {
      confirmButtonText: '确定',
      cancelButtonText: '取消',
      closeOnClickModal: false,
      inputType: 'password',
      inputPattern: /^.{5,20}$/,
      inputErrorMessage: '用户密码长度必须介于 5 和 20 之间',
    })
    value = result.value
  } catch { return }
  const res = await user.resetUserPwd(row.userId, value)
  if (!res) return
  modal.msgSuccess('密码已重置')
}

const handleImport = () => {
  upload.title = '用户导入'
  upload.open = true
}

const templateLoading = ref(false)
const importTemplate = () => {
  templateLoading.value = true
  proxy.download('system/user/importTemplate', {}, `user_template_${new Date().getTime()}.xlsx`).finally(() => {
    templateLoading.value = false
  })
}

const handleFileUploadProgress = () => {
  upload.isUploading = true
}

const handleFileSuccess = (response, file) => {
  upload.open = false
  upload.isUploading = false
  proxy.$refs.uploadRef?.handleRemove(file)
  proxy.$alert(
    "<div style='overflow: auto;overflow-x: hidden;max-height: 70vh;padding: 10px 20px 0;'>" + response.msg + '</div>',
    '导入结果',
    { dangerouslyUseHTMLString: true },
  )
  getList()
}

const submitFileForm = () => {
  proxy.$refs.uploadRef?.submit()
}

const reset = () => {
  form.value = {
    userId: undefined,
    deptId: undefined,
    userName: undefined,
    nickName: undefined,
    password: undefined,
    phonenumber: undefined,
    email: undefined,
    sex: undefined,
    status: '0',
    remark: undefined,
    postIds: [],
    roleIds: [],
  }
  proxy.resetForm('userRef')
}

const cancel = () => {
  open.value = false
  reset()
}

const handleAdd = async () => {
  reset()
  const response = await user.getUserOptionsApi()
  if (!response) return
  postOptions.value = response.data.posts
  roleOptions.value = response.data.roles
  open.value = true
  title.value = '添加用户'
  form.value.password = initPassword.value
}

const handleUpdate = async (row) => {
  reset()
  const userId = row?.userId ?? ids.value[0]
  if (userId == null) return
  const response = await user.getUser(userId)
  if (!response) return
  form.value = { ...response.data.user, postIds: response.data.postIds, roleIds: response.data.roleIds, password: '' }
  postOptions.value = response.data.posts
  roleOptions.value = response.data.roles
  open.value = true
  title.value = '修改用户'
}

const submitForm = () => {
  proxy.$refs.userRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.userId != undefined) {
        const res = await user.updateUser(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await user.addUser(form.value)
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

onBeforeUnmount(() => {
  listRunner.cancel()
  resetConfirm()
})
getDeptTree()
getList()
</script>
