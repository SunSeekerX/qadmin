<template>
  <div class="app-container max-w-[1424px]">
    <el-form :model="queryParams" ref="queryRef" v-show="showSearch" :inline="true">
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
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="openSelectUser" v-if="hasPermiOr(['system:role:add'])"
          >添加用户</el-button
        >
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['system:role:remove'])" title="是否取消选中用户授权数据项?" width="280" @confirm="cancelAuthUserAll">
          <template #reference>
            <el-button type="danger" plain icon="CircleClose" :disabled="multiple">批量取消授权</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Close" @click="handleClose">关闭</el-button>
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table ref="tableRef" v-loading="loading" :data="userList" :max-height="tableMaxHeight" @selection-change="handleSelectionChange" class="max-w-[1360px]">
      <el-table-column type="selection" width="55" align="center" />
      <el-table-column label="用户名称" prop="userName" :show-overflow-tooltip="true" />
      <el-table-column label="用户昵称" prop="nickName" :show-overflow-tooltip="true" />
      <el-table-column label="邮箱" prop="email" :show-overflow-tooltip="true" />
      <el-table-column label="手机" prop="phonenumber" :show-overflow-tooltip="true" />
      <el-table-column label="状态" align="center" prop="status" show-overflow-tooltip>
        <template #default="scope">
          <dict-tag :options="sys_normal_disable" :value="scope.row.status" />
        </template>
      </el-table-column>
      <el-table-column label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'" min-width="160">
        <template #default="scope">
          <div @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['system:role:remove'])" type="button" :class="btn({ type: 'danger' })" data-act="cancelAuth"><el-icon><CircleClose /></el-icon><span>取消授权</span></button>
          </div>
        </template>
      </el-table-column>
    </el-table>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:role_auth_user"
      @pagination="getList"
    />
    <select-user ref="selectRef" :roleId="queryParams.roleId" @ok="handleQuery" />

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="AuthUser">
import { hasPermiOr } from '@/admin/libs/permission.js'
import { allocatedUserList, authUserCancel, authUserCancelAll } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import * as tab from '@/admin/libs/tab.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/views/biz/libs/table_popper.js'
import TablePopperHost from '@/admin/views/biz/components/table_popper_host.vue'
import selectUser from './selectUser.vue'

const route = useRoute()
const { proxy } = getCurrentInstance()
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 views/biz/libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  cancelAuth: (row, el) => openConfirm(el, `确认要取消该用户"${row.userName}"角色吗？`, () => cancelAuthUser(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const userList = ref([])
const loading = ref(true)
const showSearch = ref(true)
const multiple = ref(true)
const total = ref(0)
const userIds = ref([])

const queryParams = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('system:role_auth_user', 10),
  roleId: route.params.roleId,
  userName: undefined,
  phonenumber: undefined,
})

/** 查询授权用户列表 */
const getList = async () => {
  loading.value = true
  const response = await allocatedUserList(queryParams)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 views/biz/libs/table_popper.js）
  resetConfirm()
  userList.value = response.data.rows
  total.value = response.data.total
}
// 返回按钮
function handleClose() {
  const obj = { path: '/admin/system/role' }
  tab.closeOpenPage(obj)
}
/** 搜索按钮操作 */
function handleQuery() {
  queryParams.pageNum = 1
  getList()
}
/** 重置按钮操作 */
function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}
// 多选框选中数据
function handleSelectionChange(selection) {
  userIds.value = selection.map((item) => item.userId)
  multiple.value = !selection.length
}
/** 打开授权用户表弹窗 */
function openSelectUser() {
  proxy.$refs['selectRef'].show()
}
/** 取消授权按钮操作 */
const cancelAuthUser = async (row) => {
  const res = await authUserCancel({ userId: row.userId, roleId: queryParams.roleId })
  if (!res) return
  getList()
  modal.msgSuccess('取消授权成功')
}
/** 批量取消授权按钮操作 */
const cancelAuthUserAll = async () => {
  const res = await authUserCancelAll({ roleId: queryParams.roleId, userIds: userIds.value.join(',') })
  if (!res) return
  getList()
  modal.msgSuccess('取消授权成功')
}

getList()
</script>
