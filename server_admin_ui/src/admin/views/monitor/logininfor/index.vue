<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch" label-width="68px">
      <el-form-item label="登录地址" prop="ipaddr">
        <el-input
          v-model="queryParams.ipaddr"
          placeholder="请输入登录地址"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="用户名称" prop="userName">
        <el-input
          v-model="queryParams.userName"
          placeholder="请输入用户名称"
          clearable
          style="width: calc(240px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="状态" prop="status">
        <el-select v-model="queryParams.status" placeholder="登录状态" clearable style="width: calc(240px * var(--admin-field-scale))">
          <el-option v-for="dict in sys_common_status" :key="dict.value" :label="dict.label" :value="dict.value" />
        </el-select>
      </el-form-item>
      <el-form-item label="登录时间" style="width: 308px">
        <el-date-picker
          v-model="dateRange"
          value-format="YYYY-MM-DD HH:mm:ss"
          type="daterange"
          range-separator="-"
          start-placeholder="开始日期"
          end-placeholder="结束日期"
          :default-time="[new Date(2000, 1, 1, 0, 0, 0), new Date(2000, 1, 1, 23, 59, 59)]"
        ></el-date-picker>
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:logininfor:remove'])" :title="`是否确认删除访问编号为&quot;${ids}&quot;的数据项?`" width="320" @confirm="handleDelete()">
          <template #reference>
            <el-button type="danger" plain icon="Delete" :disabled="multiple">删除</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-popconfirm v-if="hasPermiOr(['monitor:logininfor:remove'])" title="是否确认清空所有登录日志数据项?" width="280" @confirm="handleClean">
          <template #reference>
            <el-button type="danger" plain icon="Delete">清空</el-button>
          </template>
        </el-popconfirm>
      </el-col>
      <el-col :span="1.5">
        <el-button type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport" v-if="hasPermiOr(['monitor:logininfor:export'])"
          >导出</el-button
        >
      </el-col>
      <right-toolbar v-model:showSearch="showSearch" @queryTable="getList"></right-toolbar>
    </el-row>

    <el-table
      ref="logininforRef"
      v-loading="loading"
      :data="logininforList"
      :max-height="tableMaxHeight"
      @selection-change="handleSelectionChange"
      :default-sort="defaultSort"
      @sort-change="handleSortChange"
    >
      <el-table-column type="selection" width="55" align="center" />
      <el-table-column width="100" label="访问编号" align="center" prop="infoId" />
      <el-table-column width="160"
        label="用户名称"
        align="center"
        prop="userName"
        :show-overflow-tooltip="true"
        sortable="custom"
        :sort-orders="['descending', 'ascending']"
      />
      <el-table-column width="180" label="地址" align="center" prop="ipaddr" :show-overflow-tooltip="true" />
      <el-table-column width="140" label="登录地点" align="center" prop="loginLocation" :show-overflow-tooltip="true" />
      <el-table-column width="140" label="操作系统" align="center" prop="os" :show-overflow-tooltip="true" />
      <el-table-column width="140" label="浏览器" align="center" prop="browser" :show-overflow-tooltip="true" />
      <el-table-column width="110" label="登录状态" align="center" prop="status">
        <template #default="scope">
          <dict-tag :options="sys_common_status" :value="scope.row.status" />
        </template>
      </el-table-column>
      <el-table-column width="200" label="描述" align="center" prop="msg" :show-overflow-tooltip="true" />
      <el-table-column
        label="访问时间"
        align="center"
        prop="loginTime"
        sortable="custom"
        :sort-orders="['descending', 'ascending']"
        width="210"
      >
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.loginTime) }}</span>
        </template>
      </el-table-column>
    </el-table>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="monitor:logininfor"
      @pagination="getList"
    />
  </div>
</template>

<script setup name="Logininfor">
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as logininfor from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()
const { sys_common_status } = proxy.useDict('sys_common_status')

const logininforRef = ref(null)
const tableMaxHeight = useTableMaxHeight(logininforRef)
const isMobile = computed(() => useAppStore().device === 'mobile')

const logininforList = ref([])
const loading = ref(true)
const showSearch = ref(true)
const ids = ref([])
const multiple = ref(true)
const total = ref(0)
const dateRange = ref([])
const defaultSort = ref({ prop: 'loginTime', order: 'descending' })

// 查询参数
const queryParams = ref({
  pageNum: 1,
  pageSize: pagePref.initPageSize('monitor:logininfor', 10),
  ipaddr: undefined,
  userName: undefined,
  status: undefined,
  orderByColumn: undefined,
  isAsc: undefined,
})

/** 查询登录日志列表 */
const getList = async () => {
  loading.value = true
  const response = await logininfor.listLogininfor(proxy.addDateRange(queryParams.value, dateRange.value))
  loading.value = false
  if (!response) return
  logininforList.value = response.data.rows
  total.value = response.data.total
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
  queryParams.value.pageNum = 1
  logininforRef.value.sort(defaultSort.value.prop, defaultSort.value.order)
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  ids.value = selection.map((item) => item.infoId)
  multiple.value = !selection.length
}
/** 排序触发事件 */
function handleSortChange(column, prop, order) {
  queryParams.value.orderByColumn = column.prop
  queryParams.value.isAsc = column.order
  getList()
}
/** 删除按钮操作 */
// 行级传 row、批量不传参(取选中的 ids)；二次确认在模板 popconfirm 上
const handleDelete = async (row) => {
  const res = await logininfor.delLogininfor(row?.infoId ?? ids.value)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}
/** 清空按钮操作 */
const handleClean = async () => {
  const res = await logininfor.cleanLogininfor()
  if (!res) return
  getList()
  modal.msgSuccess('清空成功')
}
const exportLoading = ref(false)
/** 导出按钮操作 */
function handleExport() {
  exportLoading.value = true
  proxy
    .download(
      'monitor/logininfor/export',
      {
        ...queryParams.value,
      },
      `config_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

getList()
</script>
