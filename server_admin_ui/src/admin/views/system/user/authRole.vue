<template>
  <div class="app-container">
    <h4 class="form-header h4">基本信息</h4>
    <el-form :model="form" label-width="80px">
      <el-row>
        <el-col :span="8" :offset="2" :xs="{ span: 24, offset: 0 }">
          <el-form-item label="用户昵称" prop="nickName">
            <el-input v-model="form.nickName" disabled />
          </el-form-item>
        </el-col>
        <el-col :span="8" :offset="2" :xs="{ span: 24, offset: 0 }">
          <el-form-item label="登录账号" prop="userName">
            <el-input v-model="form.userName" disabled />
          </el-form-item>
        </el-col>
      </el-row>
    </el-form>

    <h4 class="form-header h4">角色信息</h4>
    <el-table
      v-loading="loading"
      :row-key="getRowKey"
      @row-click="clickRow"
      ref="roleRef"
      @selection-change="handleSelectionChange"
      :max-height="tableMaxHeight"
      :data="roles.slice((pageNum - 1) * pageSize, pageNum * pageSize)"
     class="max-w-[880px]">
      <el-table-column label="序号" width="55" type="index" align="center">
        <template #default="scope">
          <span>{{ (pageNum - 1) * pageSize + scope.$index + 1 }}</span>
        </template>
      </el-table-column>
      <el-table-column type="selection" :reserve-selection="true" width="55"></el-table-column>
      <el-table-column label="角色编号" align="center" prop="roleId"  show-overflow-tooltip/>
      <el-table-column label="角色名称" align="center" prop="roleName"  show-overflow-tooltip/>
      <el-table-column label="权限字符" align="center" prop="roleKey"  show-overflow-tooltip/>
      <el-table-column label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.createTime) }}</span>
        </template>
      </el-table-column>
    </el-table>

    <pagination v-show="total > 0" :total="total" v-model:page="pageNum" v-model:limit="pageSize" storage-key="system:user_auth_role" />

    <el-form label-width="100px">
      <div style=" margin-top: 30px; margin-left: -120px;text-align: center">
        <el-button type="primary" @click="submitForm()">提交</el-button>
        <el-button @click="close()">返回</el-button>
      </div>
    </el-form>
  </div>
</template>

<script setup name="AuthRole">
import { getAuthRole, updateAuthRole } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import * as tab from '@/admin/libs/tab.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const route = useRoute()
const { proxy } = getCurrentInstance()

const roleRef = ref(null)
const tableMaxHeight = useTableMaxHeight(roleRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const loading = ref(true)
const total = ref(0)
const pageNum = ref(1)
const pageSize = ref(pagePref.initPageSize('system:user_auth_role', 10))
const roleIds = ref([])
const roles = ref([])
const form = ref({
  nickName: undefined,
  userName: undefined,
  userId: undefined,
})

/** 单击选中行数据 */
function clickRow(row) {
  proxy.$refs['roleRef'].toggleRowSelection(row)
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  roleIds.value = selection.map((item) => item.roleId)
}
/** 保存选中的数据编号 */
function getRowKey(row) {
  return row.roleId
}
/** 关闭按钮 */
function close() {
  const obj = { path: '/admin/system/user' }
  tab.closeOpenPage(obj)
}
/** 提交按钮 */
const submitForm = async () => {
  const userId = form.value.userId
  const rIds = roleIds.value.join(',')
  const res = await updateAuthRole({ userId: userId, roleIds: rIds })
  if (!res) return
  modal.msgSuccess('授权成功')
  close()
}

;(async () => {
  const userId = route.params && route.params.userId
  if (userId) {
    loading.value = true
    const response = await getAuthRole(userId)
    loading.value = false
    if (!response) return
    form.value = response.data.user
    roles.value = response.data.roles
    total.value = roles.value.length
    nextTick(() => {
      roles.value.forEach((row) => {
        if (row.flag) {
          proxy.$refs['roleRef'].toggleRowSelection(row)
        }
      })
    })
  }
})()
</script>
