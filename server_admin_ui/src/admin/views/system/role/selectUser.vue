<template>
  <!-- 授权用户 -->
  <el-dialog title="选择用户" v-model="visible" :width="isMobile ? '95%' : '800px'" top="5vh" append-to-body>
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="用户名称" prop="userName">
        <el-input
          v-model="queryParams.userName"
          placeholder="请输入用户名称"
          clearable
          style="width: calc(200px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="手机号码" prop="phonenumber">
        <el-input
          v-model="queryParams.phonenumber"
          placeholder="请输入手机号码"
          clearable
          style="width: calc(200px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>
    <el-row>
      <el-table
        @row-click="clickRow"
        ref="refTable"
        :data="userList"
        @selection-change="handleSelectionChange"
        :max-height="tableMaxHeight"
      >
        <el-table-column type="selection" width="55"></el-table-column>
        <el-table-column label="用户名称" prop="userName" :show-overflow-tooltip="true" />
        <el-table-column label="用户昵称" prop="nickName" :show-overflow-tooltip="true" />
        <el-table-column label="邮箱" prop="email" :show-overflow-tooltip="true" />
        <el-table-column label="手机" prop="phonenumber" :show-overflow-tooltip="true" />
        <el-table-column label="状态" align="center" prop="status">
          <template #default="scope">
            <dict-tag :options="sys_normal_disable" :value="scope.row.status" />
          </template>
        </el-table-column>
        <el-table-column label="创建时间" align="center" prop="createTime" width="210">
          <template #default="scope">
            <span>{{ formatDateTime(scope.row.createTime) }}</span>
          </template>
        </el-table-column>
      </el-table>
      <pagination
        v-show="total > 0"
        :total="total"
        v-model:page="queryParams.pageNum"
        v-model:limit="queryParams.pageSize"
        storage-key="system:role_select_user"
        @pagination="getList"
      />
    </el-row>
    <template #footer>
      <div class="dialog-footer">
        <el-button type="primary" @click="handleSelectUser">确 定</el-button>
        <el-button @click="visible = false">取 消</el-button>
      </div>
    </template>
  </el-dialog>
</template>

<script setup name="SelectUser">
import { authUserSelectAll, unallocatedUserList } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'

const props = defineProps({
  roleId: {
    type: [Number, String],
  },
})

const { proxy } = getCurrentInstance()
const { sys_normal_disable } = proxy.useDict('sys_normal_disable')
const refTable = ref(null)
const tableMaxHeight = useTableMaxHeight(refTable)
const isMobile = computed(() => useAppStore().device === 'mobile')

const userList = ref([])
const visible = ref(false)
const total = ref(0)
const userIds = ref([])

const queryParams = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('system:role_select_user', 10),
  roleId: undefined,
  userName: undefined,
  phonenumber: undefined,
})

// 显示弹框
function show() {
  queryParams.roleId = props.roleId
  getList()
  visible.value = true
}
/**选择行 */
function clickRow(row) {
  proxy.$refs['refTable'].toggleRowSelection(row)
}
// 多选框选中数据
function handleSelectionChange(selection) {
  userIds.value = selection.map((item) => item.userId)
}
// 查询表数据
const getList = async () => {
  const res = await unallocatedUserList(queryParams)
  if (!res) return
  userList.value = res.data.rows
  total.value = res.data.total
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
const emit = defineEmits(['ok'])
/** 选择授权用户操作 */
const handleSelectUser = async () => {
  const roleId = queryParams.roleId
  const uIds = userIds.value.join(',')
  if (uIds == '') {
    modal.msgError('请选择要分配的用户')
    return
  }
  const res = await authUserSelectAll({ roleId: roleId, userIds: uIds })
  if (!res) return
  modal.msgSuccess(res.msg)
  if (res.code === 200) {
    visible.value = false
    emit('ok')
  }
}

defineExpose({
  show,
})
</script>
