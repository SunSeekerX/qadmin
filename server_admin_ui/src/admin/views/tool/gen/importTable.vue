<template>
  <!-- 导入表 -->
  <el-dialog title="导入表" v-model="visible" :width="isMobile ? '95%' : '800px'" top="5vh" append-to-body>
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="表名称" prop="tableName">
        <el-input v-model="queryParams.tableName" placeholder="请输入表名称" clearable @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item label="表描述" prop="tableComment">
        <el-input v-model="queryParams.tableComment" placeholder="请输入表描述" clearable @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>
    <el-row>
      <pagination
        v-show="total > 0"
        :total="total"
        v-model:page="queryParams.pageNum"
        v-model:limit="queryParams.pageSize"
        storage-key="tool:gen_import_table"
        @pagination="getList"
      />
      <VirtualTable
        @row-click="clickRow"
        ref="table"
        :data="dbTableList"
        @selection-change="handleSelectionChange"
        :max-height="tableMaxHeight"
      >
        <VirtualTableColumn type="selection" width="55"></VirtualTableColumn>
        <VirtualTableColumn prop="tableName" label="表名称" :show-overflow-tooltip="true"></VirtualTableColumn>
        <VirtualTableColumn prop="tableComment" label="表描述" :show-overflow-tooltip="true"></VirtualTableColumn>
        <VirtualTableColumn prop="createTime" label="创建时间" align="center" width="210">
          <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="updateTime" label="更新时间" align="center" width="210">
          <template #default="scope"><span>{{ formatDateTime(scope.row.updateTime) }}</span></template>
        </VirtualTableColumn>
      </VirtualTable>
    </el-row>
    <template #footer>
      <div class="dialog-footer">
        <el-button type="primary" @click="handleImportTable">确 定</el-button>
        <el-button @click="visible = false">取 消</el-button>
      </div>
    </template>
  </el-dialog>
</template>

<script setup>
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { listDbTable, importTable } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const total = ref(0)
const visible = ref(false)
const tables = ref([])
const dbTableList = ref([])
const { proxy } = getCurrentInstance()
const table = ref(null)
const tableMaxHeight = useTableMaxHeight(table)
const isMobile = computed(() => useAppStore().device === 'mobile')

const queryParams = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('tool:gen_import_table', 10),
  tableName: undefined,
  tableComment: undefined,
})

const emit = defineEmits(['ok'])

/** 查询参数列表 */
function show() {
  getList()
  visible.value = true
}
/** 单击选择行 */
function clickRow(row) {
  proxy.$refs.table.toggleRowSelection(row)
}
/** 多选框选中数据 */
function handleSelectionChange(selection) {
  tables.value = selection.map((item) => item.tableName)
}
/** 查询表数据 */
const getList = async () => {
  const res = await listDbTable(queryParams)
  if (!res) return
  dbTableList.value = res.data.rows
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
/** 导入按钮操作 */
const handleImportTable = async () => {
  const tableNames = tables.value.join(',')
  if (tableNames == '') {
    modal.msgError('请选择要导入的表')
    return
  }
  const res = await importTable({ tables: tableNames })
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
