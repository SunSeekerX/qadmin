<template>
  <div class="app-container">
    <el-row :gutter="20">
      <!--部门数据-->
      <el-col :span="4" :xs="24">
        <div class="head-container">
          <el-input
            v-model="deptName"
            placeholder="请输入部门名称"
            clearable
            prefix-icon="Search"
            style="margin-bottom: 20px"
          />
        </div>
        <div class="head-container">
          <el-tree
            :data="deptOptions"
            :props="{ label: 'label', children: 'children' }"
            :expand-on-click-node="false"
            :filter-node-method="filterNode"
            ref="deptTreeRef"
            node-key="id"
            highlight-current
            default-expand-all
            @node-click="handleNodeClick"
          />
        </div>
      </el-col>
      <!--用户数据-->
      <el-col :span="20" :xs="24">
        <div class="table-toolbar">
        <el-form :model="queryParams" ref="queryRef" :inline="true">
          <el-form-item label="用户名称" prop="userName">
            <el-input
              v-model="queryParams.userName"
              placeholder="请输入用户名称"
              clearable
              style="width: calc(240px * var(--admin-field-scale))"
              @keyup.enter="handleQuery"
            />
          </el-form-item>
          <el-form-item label="手机号码" prop="phonenumber">
            <el-input
              v-model="queryParams.phonenumber"
              placeholder="请输入手机号码"
              clearable
              style="width: calc(240px * var(--admin-field-scale))"
              @keyup.enter="handleQuery"
            />
          </el-form-item>
          <el-form-item label="状态" prop="status">
            <el-select v-model="queryParams.status" placeholder="用户状态" clearable style="width: calc(240px * var(--admin-field-scale))">
              <el-option v-for="dict in sys_normal_disable" :key="dict.value" :label="dict.label" :value="dict.value" />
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
            <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:user:add'])"
              >新增</el-button
            >
          </el-col>
          <el-col :span="1.5">
            <el-button
              type="success"
              plain
              icon="Edit"
              :disabled="single"
              @click="handleUpdate" v-if="hasPermiOr(['system:user:edit'])"
              >修改</el-button
            >
          </el-col>
          <el-col :span="1.5">
            <el-popconfirm v-if="hasPermiOr(['system:user:remove'])" :title="`是否确认删除用户编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
              <template #reference>
                <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
              </template>
            </el-popconfirm>
          </el-col>
          <el-col :span="1.5">
            <el-button type="info" plain icon="Upload" @click="handleImport" v-if="hasPermiOr(['system:user:import'])"
              >导入</el-button
            >
          </el-col>
          <el-col :span="1.5">
            <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['system:user:export'])"
              >导出</el-button
            >
          </el-col>
          <right-toolbar @queryTable="getList" :columns="columns"></right-toolbar>
        </el-row>
        </div>

        <pagination
          v-show="total > 0"
          :total="total"
          v-model:page="queryParams.pageNum"
          v-model:limit="queryParams.pageSize"
          storage-key="system:user"
          @pagination="getList"
        />
        <VirtualTable ref="tableRef" v-loading="loading" :data="userList" :height="tableMaxHeight" @selection-change="handleSelectionChange">
          <VirtualTableColumn type="selection" width="50" align="center" />
          <VirtualTableColumn width="100" label="用户编号" align="center" key="userId" prop="userId" v-if="columns[0].visible" />
          <VirtualTableColumn width="160"
            label="用户名称"
            align="center"
            key="userName"
            prop="userName"
            v-if="columns[1].visible"
            :show-overflow-tooltip="true"
          />
          <VirtualTableColumn width="160"
            label="用户昵称"
            align="center"
            key="nickName"
            prop="nickName"
            v-if="columns[2].visible"
            :show-overflow-tooltip="true"
          />
          <VirtualTableColumn width="140"
            label="部门"
            align="center"
            key="deptName"
            prop="dept.deptName"
            v-if="columns[3].visible"
            :show-overflow-tooltip="true"
          />
          <VirtualTableColumn
            label="手机号码"
            align="center"
            key="phonenumber"
            prop="phonenumber"
            v-if="columns[4].visible"
            width="130"
          />
          <VirtualTableColumn width="110" label="状态" align="center" key="status" v-if="columns[5].visible">
            <template #default="scope">
              <el-switch
                v-model="scope.row.status"
                active-value="0"
                inactive-value="1"
                @change="handleStatusChange(scope.row)"
              ></el-switch>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="创建时间" align="center" prop="createTime" v-if="columns[6].visible" width="210">
            <template #default="scope">
              <span>{{ formatDateTime(scope.row.createTime) }}</span>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn width="380" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
            <template #default="scope">
              <div class="table-action-stack" @click="onActionClick($event, scope.row)"><div v-if="(scope.row.userId !== 1 && hasPermiOr(['system:user:edit'])) || (scope.row.userId !== 1 && hasPermiOr(['system:user:remove'])) || (scope.row.userId !== 1 && hasPermiOr(['system:user:resetPwd']))" class="table-action-row">
                <button v-if="scope.row.userId !== 1 && hasPermiOr(['system:user:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
                <button v-if="scope.row.userId !== 1 && hasPermiOr(['system:user:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
                <button v-if="scope.row.userId !== 1 && hasPermiOr(['system:user:resetPwd'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="resetPwd"><el-icon><Key /></el-icon><span>重置密码</span></button>
                </div><div v-if="(scope.row.userId !== 1 && hasPermiOr(['system:user:edit']))" class="table-action-row"><button v-if="scope.row.userId !== 1 && hasPermiOr(['system:user:edit'])" type="button" :class="btn({ link: true, type: 'info' })" data-act="authRole"><el-icon><CircleCheck /></el-icon><span>分配角色</span></button>
              </div></div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </el-col>
    </el-row>

    <!-- 添加或修改用户配置对话框 -->
    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body>
      <el-form :model="form" :rules="rules" ref="userRef" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="用户昵称" prop="nickName">
              <el-input v-model="form.nickName" placeholder="请输入用户昵称" maxlength="30" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="归属部门" prop="deptId">
              <el-tree-select
                v-model="form.deptId"
                filterable
                :data="deptOptions"
                :props="{ value: 'id', label: 'label', children: 'children' }"
                value-key="id"
                placeholder="请选择归属部门"
                check-strictly
              />
            </el-form-item>
          </el-col>
        </el-row>
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="手机号码" prop="phonenumber">
              <el-input v-model="form.phonenumber" placeholder="请输入手机号码" maxlength="11" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="邮箱" prop="email">
              <el-input v-model="form.email" placeholder="请输入邮箱" maxlength="50" />
            </el-form-item>
          </el-col>
        </el-row>
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item v-if="form.userId == undefined" label="用户名称" prop="userName">
              <el-input v-model="form.userName" placeholder="请输入用户名称" maxlength="30" />
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item v-if="form.userId == undefined" label="用户密码" prop="password">
              <el-input
                v-model="form.password"
                placeholder="请输入用户密码"
                type="password"
                maxlength="20"
                show-password
              />
            </el-form-item>
          </el-col>
        </el-row>
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="用户性别">
              <el-select v-model="form.sex" placeholder="请选择">
                <el-option
                  v-for="dict in sys_user_sex"
                  :key="dict.value"
                  :label="dict.label"
                  :value="dict.value"
                ></el-option>
              </el-select>
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="状态">
              <el-radio-group v-model="form.status">
                <el-radio v-for="dict in sys_normal_disable" :key="dict.value" :value="dict.value">{{
                  dict.label
                }}</el-radio>
              </el-radio-group>
            </el-form-item>
          </el-col>
        </el-row>
        <el-row>
          <el-col :span="12" :xs="24">
            <el-form-item label="岗位">
              <el-select v-model="form.postIds" multiple filterable placeholder="搜索并选择岗位">
                <el-option
                  v-for="item in postOptions"
                  :key="item.postId"
                  :label="item.postName"
                  :value="item.postId"
                  :disabled="item.status == 1"
                ></el-option>
              </el-select>
            </el-form-item>
          </el-col>
          <el-col :span="12" :xs="24">
            <el-form-item label="角色">
              <el-select v-model="form.roleIds" multiple filterable placeholder="搜索并选择角色">
                <el-option
                  v-for="item in roleOptions"
                  :key="item.roleId"
                  :label="item.roleName"
                  :value="item.roleId"
                  :disabled="item.status == 1"
                ></el-option>
              </el-select>
            </el-form-item>
          </el-col>
        </el-row>
        <el-row>
          <el-col :span="24">
            <el-form-item label="备注">
              <el-input v-model="form.remark" type="textarea" placeholder="请输入内容"></el-input>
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

    <!-- 用户导入对话框 -->
    <el-dialog :title="upload.title" v-model="upload.open" :width="isMobile ? '95%' : '400px'" append-to-body>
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
          <div class="el-upload__tip text-center">
            <div class="el-upload__tip"> <el-checkbox v-model="upload.updateSupport" />是否更新已经存在的用户数据 </div>
            <span>仅允许导入xls、xlsx格式文件。</span>
            <el-button type="primary" :loading="templateLoading" @click="importTemplate">下载模板</el-button>
          </div>
        </template>
      </el-upload>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" @click="submitFileForm">确 定</el-button>
          <el-button @click="upload.open = false">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <el-dialog v-model="assignmentOpen" title="分配角色" width="min(850px, 96vw)" class="dialog-tall" append-to-body destroy-on-close :close-on-click-modal="!assignmentBusy" :close-on-press-escape="!assignmentBusy" :show-close="!assignmentBusy">
      <UserRolesPanel v-if="assignmentOpen && assignmentUserId != null" :user-id="assignmentUserId" @busy="assignmentBusy = $event" @cancel="assignmentOpen = false" @saved="assignmentSaved" />
    </el-dialog>
    <TablePopperHost />
  </div>
</template>

<script setup name="User">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { getToken } from '@/admin/libs/auth.js'
import * as user from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import UserRolesPanel from './user_roles_panel.vue'

const { proxy } = getCurrentInstance()
const { sys_normal_disable, sys_user_sex } = proxy.useDict('sys_normal_disable', 'sys_user_sex')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const assignmentOpen = ref(false)
const assignmentBusy = ref(false)
const assignmentUserId = ref(null)
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  resetPwd: (row) => handleResetPwd(row),
  authRole: (row) => handleAuthRole(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除用户编号为"${row.userId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const userList = ref([])
const open = ref(false)
const loading = ref(true)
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
/*** 用户导入参数 */
const upload = reactive({
  // 是否显示弹出层（用户导入）
  open: false,
  // 弹出层标题（用户导入）
  title: '',
  // 是否禁用上传
  isUploading: false,
  // 是否更新已经存在的用户数据
  updateSupport: 0,
  // 设置上传的请求头部
  headers: { Authorization: 'Bearer ' + getToken() },
})
const uploadImportUrl = computed(() => getBaseApi() + '/system/user/importData')
// 列显隐信息
const columns = ref([
  { key: 0, label: `用户编号`, visible: true },
  { key: 1, label: `用户名称`, visible: true },
  { key: 2, label: `用户昵称`, visible: true },
  { key: 3, label: `部门`, visible: true },
  { key: 4, label: `手机号码`, visible: true },
  { key: 5, label: `状态`, visible: true },
  { key: 6, label: `创建时间`, visible: true },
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

/** 通过条件过滤节点  */
const filterNode = (value, data) => {
  if (!value) return true
  return data.label.indexOf(value) !== -1
}
/** 根据名称筛选部门树 */
watch(deptName, (val) => {
  proxy.$refs['deptTreeRef'].filter(val)
})
/** 查询部门下拉树结构 */
async function getDeptTree() {
  const response = await user.userDeptTreeSelect()
  if (!response) return
  deptOptions.value = response.data
}
/** 查询用户列表 */
async function getList() {
  loading.value = true
  const res = await user.listUser(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!res) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  userList.value = res.data.rows
  total.value = res.data.total
}
/** 节点单击事件 */
function handleNodeClick(data) {
  queryParams.value.deptId = data.id
  handleQuery()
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
  queryParams.value.deptId = undefined
  proxy.$refs.deptTreeRef.setCurrentKey(null)
  handleQuery()
}
/** 删除按钮操作 */
async function handleDelete(row) {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const userIds = row?.userId ?? ids.value
  const res = await user.delUser(userIds)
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
/** 用户状态修改  */
async function handleStatusChange(row) {
  let text = row.status === '0' ? '启用' : '停用'
  try { await modal.confirm('确认要"' + text + '""' + row.userName + '"用户吗?') } catch { row.status = row.status === '0' ? '1' : '0'; return }
  const res = await user.changeUserStatus(row.userId, row.status)
  if (!res) { row.status = row.status === '0' ? '1' : '0'; return }
  modal.msgSuccess(text + '成功')
}
/** 更多操作 */
function handleCommand(command, row) {
  switch (command) {
    case 'handleResetPwd':
      handleResetPwd(row)
      break
    case 'handleAuthRole':
      handleAuthRole(row)
      break
    default:
      break
  }
}
/** 跳转角色分配 */
function handleAuthRole(row) {
  assignmentUserId.value = row.userId
  assignmentBusy.value = false
  assignmentOpen.value = true
}
const assignmentSaved = async () => {
  assignmentBusy.value = false
  assignmentOpen.value = false
  await getList()
}
/** 重置密码按钮操作 */
async function handleResetPwd(row) {
  let value
  try {
    const result = await proxy.$prompt('请输入"' + row.userName + '"的新密码', '提示', {
      confirmButtonText: '确定',
      cancelButtonText: '取消',
      closeOnClickModal: false,
      inputPattern: /^.{5,20}$/,
      inputErrorMessage: '用户密码长度必须介于 5 和 20 之间',
    })
    value = result.value
  } catch { return }
  const res = await user.resetUserPwd(row.userId, value)
  if (!res) return
  modal.msgSuccess('修改成功，新密码是：' + value)
}
/** 选择条数  */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.userId)
  single.value = selection.length != 1
  multiple.value = !selection.length
}
/** 导入按钮操作 */
function handleImport() {
  upload.title = '用户导入'
  upload.open = true
}
const templateLoading = ref(false)
/** 下载模板操作 */
function importTemplate() {
  templateLoading.value = true
  proxy.download('system/user/importTemplate', {}, `user_template_${new Date().getTime()}.xlsx`).finally(() => {
    templateLoading.value = false
  })
}
/**文件上传中处理 */
const handleFileUploadProgress = (event, file, fileList) => {
  upload.isUploading = true
}
/** 文件上传成功处理 */
const handleFileSuccess = (response, file, fileList) => {
  upload.open = false
  upload.isUploading = false
  proxy.$refs['uploadRef'].handleRemove(file)
  proxy.$alert(
    "<div style='overflow: auto;overflow-x: hidden;max-height: 70vh;padding: 10px 20px 0;'>" + response.msg + '</div>',
    '导入结果',
    { dangerouslyUseHTMLString: true },
  )
  getList()
}
/** 提交上传文件 */
function submitFileForm() {
  proxy.$refs['uploadRef'].submit()
}
/** 重置操作表单 */
function reset() {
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
/** 取消按钮 */
function cancel() {
  open.value = false
  reset()
}
/** 新增按钮操作 */
async function handleAdd() {
  reset()
  const response = await user.getUserOptionsApi()
  if (!response) return
  postOptions.value = response.data.posts
  roleOptions.value = response.data.roles
  open.value = true
  title.value = '添加用户'
  form.value.password = initPassword.value
}
/** 修改按钮操作 */
async function handleUpdate(row) {
  reset()
  const userId = row?.userId ?? ids.value
  const response = await user.getUser(userId)
  if (!response) return
  form.value = response.data.user
  postOptions.value = response.data.posts
  roleOptions.value = response.data.roles
  form.value.postIds = response.data.postIds
  form.value.roleIds = response.data.roleIds
  open.value = true
  title.value = '修改用户'
  form.password = ''
}
/** 提交按钮 */
function submitForm() {
  proxy.$refs['userRef'].validate(async (valid) => {
    if (!valid) return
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
  })
}

getDeptTree()
getList()
</script>
