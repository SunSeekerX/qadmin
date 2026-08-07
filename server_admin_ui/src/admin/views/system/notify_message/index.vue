<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
      <el-form-item label="状态" prop="readStatus">
        <el-select v-model="queryParams.readStatus" placeholder="是否已读" clearable style="width: calc(160px * var(--admin-field-scale))">
          <el-option label="未读" value="0" />
          <el-option label="已读" value="1" />
        </el-select>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Check" @click="handleReadAll">全部已读</el-button>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm title="是否确认删除选中消息？" width="240" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table ref="tableRef" v-loading="loading" :data="messageList" :max-height="tableMaxHeight" @selection-change="handleSelectionChange">
      <el-table-column type="selection" width="50" align="center" />
      <el-table-column label="分类" align="center" prop="templateType" width="100" />
      <el-table-column label="发送人" align="center" prop="templateNickname" width="120" />
      <el-table-column label="内容" align="center" prop="templateContent" :show-overflow-tooltip="true" />
      <el-table-column label="状态" align="center" width="90">
        <template #default="scope">
          <el-tag :type="scope.row.readStatus === '1' ? 'info' : 'danger'">{{ scope.row.readStatus === '1' ? '已读' : '未读' }}</el-tag>
        </template>
      </el-table-column>
      <el-table-column label="时间" align="center" prop="createTime" width="210">
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button v-if="scope.row.readStatus === '0'" type="info" @click="handleRead(scope.row)">标记已读</el-button>
          <el-popconfirm title="是否确认删除该条消息？" width="240" @confirm="handleDelete(scope.row)">
            <template #reference>
              <el-button type="danger" icon="Delete">删除</el-button>
            </template>
          </el-popconfirm>
        </template>
      </el-table-column>
    </el-table>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:notify_message"
      @pagination="getList"
    />
  </div>
</template>

<script setup name="NotifyMessage">
import { myNotifyList, readNotify, readAllNotify, delNotifyMessage } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const messageList = ref([])
const loading = ref(true)
const showSearch = ref(true)
const total = ref(0)
const ids = ref([])
const multiple = ref(true)

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:notify_message', 10),
    readStatus: undefined,
  },
})
const { queryParams } = toRefs(data)

async function getList() {
  loading.value = true
  const response = await myNotifyList(queryParams.value)
  loading.value = false
  if (!response) return
  messageList.value = response.data.rows
  total.value = response.data.total
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.id)
  multiple.value = !selection.length
}

async function handleRead(row) {
  const res = await readNotify([row.id])
  if (!res) return
  getList()
}

async function handleReadAll() {
  const res = await readAllNotify()
  if (!res) return
  modal.msgSuccess('已全部标记已读')
  getList()
}

async function handleDelete(row) {
  // 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
  const delIds = row?.id ? [row.id] : ids.value
  const res = await delNotifyMessage(delIds.join(','))
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
