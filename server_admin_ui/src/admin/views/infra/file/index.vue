<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">
      <el-form-item label="文件名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入文件名" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-upload
          :action="uploadUrl"
          :headers="uploadHeaders"
          :show-file-list="false"
          :on-success="handleUploadSuccess"
          :on-error="handleUploadError"
        >
          <el-button type="primary" plain icon="Upload" v-if="hasPermiOr(['infra:file:add'])">上传文件</el-button>
        </el-upload>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['infra:file:remove'])" title="是否确认删除选中文件？" width="240" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table ref="tableRef" v-loading="loading" :data="fileList" :max-height="tableMaxHeight" @selection-change="handleSelectionChange">
      <el-table-column type="selection" width="50" align="center" />
      <el-table-column label="编号" align="center" prop="id" width="80" />
      <el-table-column label="文件名" align="center" prop="name" :show-overflow-tooltip="true" />
      <el-table-column label="类型" align="center" prop="type" width="160" :show-overflow-tooltip="true" />
      <el-table-column label="大小" align="center" prop="size" width="110">
        <template #default="scope">{{ formatSize(scope.row.size) }}</template>
      </el-table-column>
      <el-table-column label="上传时间" align="center" prop="createTime" width="210">
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </el-table-column>
      <el-table-column label="操作" align="center" class-name="small-padding fixed-width" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <el-button type="info" icon="Download" @click="handleDownload(scope.row)">下载</el-button>
          <el-popconfirm v-if="hasPermiOr(['infra:file:remove'])" :title="`是否确认删除文件&quot;${scope.row.name}&quot;？`" width="280" @confirm="handleDelete(scope.row)">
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
      storage-key="infra:file"
      @pagination="getList"
    />
  </div>
</template>

<script setup name="File">
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listFile, delFile } from '@/admin/libs/http_api.js'
import { getToken } from '@/admin/libs/auth.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { storage, SysKeys } from '@/shared/libs/storage/index.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const fileList = ref([])
const loading = ref(true)
const showSearch = ref(true)
const total = ref(0)
const ids = ref([])
const multiple = ref(true)

const uploadUrl = computed(() => getBaseApi() + '/infra/file/upload')
const uploadHeaders = computed(() => {
  const headers = { Authorization: 'Bearer ' + getToken() }
  const tenantId = storage.get(SysKeys.tenantId, null)
  if (tenantId) headers['tenant-id'] = tenantId
  return headers
})

const data = reactive({
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('infra:file', 10),
    name: undefined,
  },
})
const { queryParams } = toRefs(data)

const formatSize = (size) => {
  if (!size) return '0 B'
  if (size < 1024) return size + ' B'
  if (size < 1024 * 1024) return (size / 1024).toFixed(1) + ' KB'
  return (size / 1024 / 1024).toFixed(1) + ' MB'
}

async function getList() {
  loading.value = true
  const response = await listFile(queryParams.value)
  loading.value = false
  if (!response) return
  fileList.value = response.data.rows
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

function handleUploadSuccess() {
  modal.msgSuccess('上传成功')
  getList()
}

function handleUploadError() {
  modal.msgError('上传失败')
}

function handleDownload(row) {
  // 改走带鉴权的 blob 下载(window.open 无法携带 token)，对齐后端 infra:file:query 鉴权
  proxy.download('/infra/file/download/' + row.id, {}, row.name, { method: 'GET' })
}

// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
async function handleDelete(row) {
  const delIds = row?.id ?? ids.value
  const res = await delFile(delIds)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
