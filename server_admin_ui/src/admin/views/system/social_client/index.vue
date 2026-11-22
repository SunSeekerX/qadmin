<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="名称" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入名称" clearable class="field-w-40" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="状态" clearable style="width: calc(140px * var(--admin-field-scale))">
          <el-option label="正常" value="0" />
          <el-option label="停用" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['system:social-client:add'])">新增</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:social_client"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="clientList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="名称" align="center" prop="name" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="平台类型" align="center" prop="type" width="120"  show-overflow-tooltip/>
      <VirtualTableColumn label="clientId" align="center" prop="clientId" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="状态" align="center" width="90">
        <template #default="scope">
          <span :class="tag({ type: scope.row.status === '0' ? 'success' : 'danger' })">{{ scope.row.status === '0' ? '正常' : '停用' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="200">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:social-client:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['system:social-client:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '640px'" append-to-body>
      <el-form ref="clientRef" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="名称" prop="name">
          <el-input v-model="form.name" />
        </el-form-item>
        <el-form-item label="平台类型" prop="type">
          <el-select v-model="form.type" class="w-full" allow-create filterable default-first-option placeholder="如 github/gitee">
            <el-option label="GitHub" value="github" />
            <el-option label="Gitee" value="gitee" />
            <el-option label="钉钉" value="dingtalk" />
            <el-option label="企业微信" value="wechat" />
          </el-select>
        </el-form-item>
        <el-form-item label="clientId" prop="clientId">
          <el-input v-model="form.clientId" />
        </el-form-item>
        <el-form-item label="clientSecret" prop="clientSecret">
          <el-input v-model="form.clientSecret" type="password" show-password />
        </el-form-item>
        <el-form-item label="授权地址" prop="authorizeUrl">
          <el-input v-model="form.authorizeUrl" placeholder="OAuth2 authorize endpoint" />
        </el-form-item>
        <el-form-item label="令牌地址" prop="tokenUrl">
          <el-input v-model="form.tokenUrl" placeholder="OAuth2 token endpoint" />
        </el-form-item>
        <el-form-item label="用户信息地址" prop="userInfoUrl">
          <el-input v-model="form.userInfoUrl" placeholder="userinfo endpoint" />
        </el-form-item>
        <el-form-item label="授权范围">
          <el-input v-model="form.scope" placeholder="scope，可选" />
        </el-form-item>
        <el-row>
          <el-col :span="8" :xs="24">
            <el-form-item label="openid字段">
              <el-input v-model="form.openidField" placeholder="id" />
            </el-form-item>
          </el-col>
          <el-col :span="8" :xs="24">
            <el-form-item label="昵称字段" label-width="auto">
              <el-input v-model="form.nicknameField" placeholder="name" />
            </el-form-item>
          </el-col>
          <el-col :span="8" :xs="24">
            <el-form-item label="头像字段" label-width="auto">
              <el-input v-model="form.avatarField" placeholder="avatar_url" />
            </el-form-item>
          </el-col>
        </el-row>
        <el-form-item label="状态">
          <el-radio-group v-model="form.status">
            <el-radio value="0">正常</el-radio>
            <el-radio value="1">停用</el-radio>
          </el-radio-group>
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button type="primary" @click="submitForm">确 定</el-button>
        <el-button @click="cancel">取 消</el-button>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="SocialClient">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listSocialClient, getSocialClient, addSocialClient, updateSocialClient, delSocialClient } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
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
  delete: (row, el) => openConfirm(el, '是否确认删除该客户端？', () => handleDelete(row), { width: 240 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const clientList = ref([])
const open = ref(false)
const loading = ref(true)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:social_client', 10),
    name: undefined,
    status: undefined,
  },
  rules: {
    type: [{ required: true, message: '平台类型不能为空', trigger: 'change' }],
    clientId: [{ required: true, message: 'clientId 不能为空', trigger: 'blur' }],
    authorizeUrl: [{ required: true, message: '授权地址不能为空', trigger: 'blur' }],
    tokenUrl: [{ required: true, message: '令牌地址不能为空', trigger: 'blur' }],
    userInfoUrl: [{ required: true, message: '用户信息地址不能为空', trigger: 'blur' }],
  },
})
const { queryParams, form, rules } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await listSocialClient(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetConfirm()
  clientList.value = response.data.rows
  total.value = response.data.total
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  form.value = {
    id: undefined,
    name: undefined,
    type: undefined,
    clientId: undefined,
    clientSecret: undefined,
    authorizeUrl: undefined,
    tokenUrl: undefined,
    userInfoUrl: undefined,
    scope: undefined,
    openidField: 'id',
    nicknameField: 'name',
    avatarField: 'avatar_url',
    status: '0',
  }
  proxy.resetForm('clientRef')
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleAdd() {
  reset()
  open.value = true
  title.value = '新增客户端'
}

async function handleUpdate(row) {
  reset()
  const response = await getSocialClient(row.id)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改客户端'
}

function submitForm() {
  proxy.$refs['clientRef'].validate(async (valid) => {
    if (!valid) return
    const api = form.value.id !== undefined ? updateSocialClient : addSocialClient
    const res = await api(form.value)
    if (!res) return
    modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}

async function handleDelete(row) {
  const res = await delSocialClient(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
