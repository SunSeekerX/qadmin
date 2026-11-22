<!-- src/views/monitor/resource/index.vue 资源监控（数据库浏览 + Redis 内存） -->
<template>
  <div class="app-container">
    <!-- 工具栏 -->
    <div class="mb-4 flex flex-wrap gap-2 items-center">
      <el-radio-group v-model="viewMode">
        <el-radio-button value="tables">数据库</el-radio-button>
        <el-radio-button value="redis">Redis 内存</el-radio-button>
        <el-radio-button v-if="hasRole('admin')" value="go_memory">Go 内存</el-radio-button>
        <el-radio-button value="schemaDiff">结构漂移</el-radio-button>
      </el-radio-group>
      <el-button v-if="viewMode !== 'go_memory'" @click="refresh" :loading="loading">刷新</el-button>
    </div>

    <!-- 数据库视图 -->
    <GoMemoryPanel v-if="viewMode === 'go_memory' && hasRole('admin')" />

    <template v-if="viewMode === 'tables'">
      <div class="mb-2 flex flex-wrap gap-2 items-center">
        <el-input v-model="searchText" placeholder="搜索表名/注释" clearable prefix-icon="Search" style="width: calc(240px * var(--admin-field-scale))" />
        <el-button icon="CopyDocument" @click="copyAllTables">复制全部表信息</el-button>
      </div>
      <div v-if="tables.length" class="mb-2 text-sm text-gray-500">
        共 {{ tables.length }} 张表，数据总量 {{ formatSize(tables.reduce((s, t) => s + (Number(t.dataLength) || 0), 0)) }}
      </div>

      <VirtualTable ref="tableRef" :data="filteredTables" v-loading="tableLoading" border @row-click="openDetail"
        highlight-current-row class="cursor-pointer"
        :height="tableMaxHeight" row-key="tableName"
        :default-sort="{ prop: 'tableName', order: 'ascending' }">
        <VirtualTableColumn label="表名" prop="tableName" min-width="240" sortable show-overflow-tooltip />
        <VirtualTableColumn label="引擎" prop="engine" width="100" sortable  show-overflow-tooltip/>
        <VirtualTableColumn label="行数" width="100" align="right" sortable :sort-method="(a, b) => (Number(a.tableRows) || 0) - (Number(b.tableRows) || 0)">
          <template #default="{ row }">{{ formatNum(row.tableRows) }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="数据大小" width="120" align="right" sortable :sort-method="(a, b) => (Number(a.dataLength) || 0) - (Number(b.dataLength) || 0)">
          <template #default="{ row }">{{ formatSize(row.dataLength) }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="索引大小" width="120" align="right" sortable :sort-method="(a, b) => (Number(a.indexLength) || 0) - (Number(b.indexLength) || 0)">
          <template #default="{ row }">{{ formatSize(row.indexLength) }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="自增值" prop="autoIncrement" width="120" align="right" sortable :sort-method="(a, b) => (Number(a.autoIncrement) || 0) - (Number(b.autoIncrement) || 0)"  show-overflow-tooltip/>
        <VirtualTableColumn label="注释" prop="tableComment" min-width="200"  show-overflow-tooltip/>
        <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
             委托带 .stop：整表有 @row-click="openDetail"，与原 el-button 的 @click.stop 语义一致 -->
        <VirtualTableColumn label="操作" width="100" fixed="right" align="left" class-name="small-padding fixed-width table-action-cell">
          <template #default="{ row }">
            <div class="table-action-row" @click.stop="onActionClick($event, row)">
              <button type="button" :class="btn({ link: true, type: 'primary' })" data-act="trend">趋势</button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>

      <!-- 趋势弹窗 -->
      <el-dialog v-model="trendVisible" :title="`${trendTableName} 大小趋势`" :width="isMobile ? '95%' : '700px'" destroy-on-close @closed="disposeTrendChart">
        <div class="flex gap-2 mb-3">
          <el-radio-group v-model="trendDays" @change="loadTrend">
            <el-radio-button :value="1">24h</el-radio-button>
            <el-radio-button :value="7">7天</el-radio-button>
            <el-radio-button :value="30">30天</el-radio-button>
          </el-radio-group>
        </div>
        <div v-if="trendNoData" class="text-center text-gray-400 py-12">暂无趋势数据，等待下次采集 (每 6 小时)</div>
        <div v-else ref="trendChartRef" style="height: 300px" />
      </el-dialog>

      <!-- 详情抽屉 -->
      <el-drawer v-model="drawerVisible" :title="currentTable" size="70%" destroy-on-close>
        <div class="mb-3">
          <el-button icon="CopyDocument" @click="copyFullInfo" :loading="fullInfoLoading">复制完整信息 (给 AI)</el-button>
        </div>
        <el-tabs v-model="activeTab" @tab-change="onTabChange">
          <el-tab-pane label="列信息" name="columns">
            <el-button class="mb-2" icon="CopyDocument" @click="copyColumns">复制列信息</el-button>
            <VirtualTable v-loading="columnsLoading" :data="dbColumns" max-height="min(400px, 50dvh)">
              <VirtualTableColumn label="列名" prop="columnName" width="200"  show-overflow-tooltip/>
              <VirtualTableColumn label="类型" prop="columnType" width="180"  show-overflow-tooltip/>
              <VirtualTableColumn label="可空" prop="isNullable" width="80"  show-overflow-tooltip/>
              <VirtualTableColumn label="默认值" prop="columnDefault" width="140"  show-overflow-tooltip/>
              <VirtualTableColumn label="Key" prop="columnKey" width="80"  show-overflow-tooltip/>
              <VirtualTableColumn label="Extra" prop="extra" width="180"  show-overflow-tooltip/>
              <VirtualTableColumn label="注释" prop="columnComment" min-width="200"  show-overflow-tooltip/>
            </VirtualTable>
          </el-tab-pane>

          <el-tab-pane label="索引" name="indexes">
            <el-button class="mb-2" icon="CopyDocument" @click="copyIndexes">复制索引信息</el-button>
            <VirtualTable v-loading="indexesLoading" :data="indexes" max-height="min(400px, 50dvh)">
              <VirtualTableColumn label="索引名" prop="Key_name" width="200"  show-overflow-tooltip/>
              <VirtualTableColumn label="列名" prop="Column_name" width="200"  show-overflow-tooltip/>
              <VirtualTableColumn label="唯一" width="80">
                <template #default="{ row }">{{ row.Non_unique === 0 ? 'YES' : 'NO' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="类型" prop="Index_type" width="120"  show-overflow-tooltip/>
              <VirtualTableColumn label="序号" prop="Seq_in_index" width="80"  show-overflow-tooltip/>
              <VirtualTableColumn label="基数" prop="Cardinality" width="120"  show-overflow-tooltip/>
            </VirtualTable>
          </el-tab-pane>

          <el-tab-pane label="数据" name="data">
            <div class="mb-2 flex items-center gap-2 flex-wrap">
              <el-select v-model="dataQuery.filterColumn" placeholder="选择列" clearable
                style="width: calc(160px * var(--admin-field-scale))" @change="onFilterColumnChange" filterable>
                <el-option v-for="col in tableData.columns" :key="col" :label="col" :value="col" />
              </el-select>
              <el-input v-model="dataQuery.filterValue" placeholder="模糊匹配" clearable
                style="width: calc(200px * var(--admin-field-scale))" @keyup.enter="handleDataQuery" :disabled="!dataQuery.filterColumn" />
              <el-button type="primary" icon="Search" @click="handleDataQuery"
                :disabled="!dataQuery.filterColumn">搜索</el-button>
              <el-button icon="Refresh" @click="handleDataReset">重置</el-button>
              <el-input v-model="quickId" placeholder="ID 跳转" clearable
                style="width: calc(120px * var(--admin-field-scale))" @keyup.enter="handleQuickId" />
              <div class="flex-1" />
              <span v-if="tableData.total" class="text-sm text-gray-400">共 {{ tableData.total }} 行</span>
              <el-button icon="CopyDocument" @click="copyData">复制</el-button>
              <el-dropdown @command="handleExport">
                <el-button>导出 <el-icon class="el-icon--right"><ArrowDown /></el-icon></el-button>
                <template #dropdown>
                  <el-dropdown-menu>
                    <el-dropdown-item command="json">JSON</el-dropdown-item>
                    <el-dropdown-item command="csv">CSV</el-dropdown-item>
                  </el-dropdown-menu>
                </template>
              </el-dropdown>
            </div>

            <pagination v-show="tableData.total > 0" :total="tableData.total"
              v-model:page="dataQuery.pageNum" v-model:limit="dataQuery.pageSize"
              @pagination="loadData" :auto-scroll="false" storage-key="monitor:database" />
            <VirtualTable ref="dataTableRef" v-loading="dataLoading" :data="tableData.rows" max-height="min(500px, 50dvh)"
              style="width: 100%" @sort-change="handleDataSortChange" @row-click="openRowDetail"
              highlight-current-row class="cursor-pointer">
              <VirtualTableColumn type="index" label="#" width="60" align="center"
                :index="(i) => (dataQuery.pageNum - 1) * dataQuery.pageSize + i + 1" />
              <VirtualTableColumn v-for="col in tableData.columns" :key="col" :label="col" :prop="col"
                min-width="150" sortable="custom" :sort-orders="['descending', 'ascending', null]">
                <template #default="{ row }">
                  <span v-if="row[col] === null" class="text-gray-400 italic">NULL</span>
                  <span v-else-if="isJsonOrLong(row[col])" class="text-blue-500 cursor-pointer hover:underline"
                    @click.stop="previewCell(col, row[col])">{{ truncateText(row[col]) }}</span>
                  <span v-else>{{ row[col] }}</span>
                </template>
              </VirtualTableColumn>
            </VirtualTable>

          </el-tab-pane>

          <el-tab-pane label="建表语句" name="createSql">
            <el-button class="mb-2" icon="CopyDocument" @click="copyCreateSql">复制建表语句</el-button>
            <pre class="bg-gray-50 dark:bg-gray-800 p-4 rounded text-sm overflow-auto max-h-600px whitespace-pre-wrap">{{ createSql }}</pre>
          </el-tab-pane>
        </el-tabs>

        <!-- 单元格预览 -->
        <el-dialog v-model="cellPreviewVisible" :title="cellPreviewTitle" :width="isMobile ? '95%' : '700px'" append-to-body>
          <pre class="bg-gray-50 dark:bg-gray-800 p-4 rounded text-sm overflow-auto max-h-500px whitespace-pre-wrap break-all">{{ cellPreviewContent }}</pre>
          <template #footer>
            <el-button icon="CopyDocument" @click="copyToClipboard(cellPreviewContent)">复制</el-button>
          </template>
        </el-dialog>

        <!-- 行详情 -->
        <el-dialog v-model="rowDetailVisible" title="行详情" :width="isMobile ? '95%' : '650px'" append-to-body>
          <VirtualTable :data="rowDetailData" max-height="min(500px, 50dvh)">
            <VirtualTableColumn label="列名" prop="column" width="200" />
            <VirtualTableColumn label="值" min-width="350">
              <template #default="{ row }">
                <span v-if="row.value === null" class="text-gray-400 italic">NULL</span>
                <span v-else-if="isJsonOrLong(row.value)" class="text-blue-500 cursor-pointer hover:underline"
                  @click="previewCell(row.column, row.value)">{{ truncateText(row.value) }}</span>
                <span v-else>{{ row.value }}</span>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </el-dialog>
      </el-drawer>
    </template>

    <!-- Redis 内存视图 -->
    <template v-if="viewMode === 'redis'">
      <div v-if="redisSnapshot" class="grid grid-cols-2 md:grid-cols-4 gap-3 mb-4">
        <div class="border rounded-lg p-3">
          <div class="text-sm text-gray-400">总 Key 数</div>
          <div class="text-lg font-semibold mt-1">{{ formatNum(redisSnapshot.totalKeys) }}</div>
        </div>
        <div class="border rounded-lg p-3">
          <div class="text-sm text-gray-400">已用内存</div>
          <div class="text-lg font-semibold mt-1">{{ redisSnapshot.usedMemoryHuman }}</div>
        </div>
        <div class="border rounded-lg p-3">
          <div class="text-sm text-gray-400">采样 Key 数</div>
          <div class="text-lg font-semibold mt-1">{{ formatNum(redisSnapshot.sampledKeys) }}</div>
        </div>
        <div class="border rounded-lg p-3">
          <div class="text-sm text-gray-400">快照时间</div>
          <div class="text-sm mt-1">{{ formatTime(redisSnapshot.snapshotAt) }}</div>
        </div>
      </div>
      <div v-else-if="!redisLoading" class="text-center text-gray-400 py-8">暂无数据，等待首次采集 (每小时第 30 分钟)</div>

      <div v-if="redisHistory.length > 1" ref="redisChartRef" style="height: 200px" class="mb-4" />

      <template v-if="redisSnapshot?.topKeys?.length">
        <h4 class="text-sm font-semibold mb-2">Top {{ redisSnapshot.topKeys.length }} 大 Key</h4>
        <VirtualTable :data="redisSnapshot.topKeys" border :max-height="300">
          <VirtualTableColumn prop="key" label="Key" min-width="300" show-overflow-tooltip />
          <VirtualTableColumn label="大小" width="120" align="right">
            <template #default="{ row }">{{ formatBytes(row.bytes) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn prop="type" label="类型" width="100" align="center"  show-overflow-tooltip/>
          <VirtualTableColumn label="TTL" width="100" align="right">
            <template #default="{ row }">{{ row.ttl === -1 ? '无' : row.ttl === -2 ? '已过期' : row.ttl + 's' }}</template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>

      <template v-if="redisSnapshot?.prefixStats?.length">
        <h4 class="text-sm font-semibold mt-4 mb-2">前缀分布 (采样)</h4>
        <VirtualTable :data="redisSnapshot.prefixStats" border :max-height="300">
          <VirtualTableColumn prop="prefix" label="前缀" min-width="250" show-overflow-tooltip />
          <VirtualTableColumn prop="count" label="Key 数量" width="120" align="right"  show-overflow-tooltip/>
          <VirtualTableColumn label="占用" width="120" align="right">
            <template #default="{ row }">{{ formatBytes(row.totalBytes) }}</template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>
    </template>

    <!-- 结构漂移视图：只读对比，不提供执行入口（本项目表结构由 init.sql 清库重建维护） -->
    <template v-if="viewMode === 'schemaDiff'">
      <el-alert type="info" :closable="false" class="mb-3">
        <template #title>init.sql vs 数据库实际结构的差异</template>
        对比初始化基线与当前库的实际结构，列出建议调整语句。
        本页<strong>只看不执行</strong>：本项目表结构由 server_data/shared/mysql/init.sql 清库重建维护，
        发现差异后先核对基线与实际库，按项目重建流程处理；本页不会执行这些语句。
      </el-alert>

      <div v-if="schemaDiff" class="mb-3 flex flex-wrap gap-4 items-center text-sm">
        <span>库：<strong>{{ schemaDiff.database }}</strong></span>
        <span>差异语句：<strong :class="schemaDiff.total ? 'text-[var(--el-color-warning)]' : 'text-[var(--el-color-success)]'">{{ schemaDiff.total }}</strong></span>
        <span v-if="schemaDiff.dangerousCount">含危险语句：<strong class="text-[var(--el-color-danger)]">{{ schemaDiff.dangerousCount }}</strong></span>
        <el-button v-if="schemaDiff.total" icon="CopyDocument" @click="copySchemaDiff">复制全部语句</el-button>
      </div>

      <el-empty v-if="schemaDiff && !schemaDiff.total" description="无结构漂移：init.sql 与库一致" />

      <VirtualTable v-else-if="schemaDiff" :data="schemaDiff.statements" border :max-height="600">
        <VirtualTableColumn prop="index" label="#" width="60" align="center"  show-overflow-tooltip/>
        <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
        <VirtualTableColumn label="类型" width="110" align="center">
          <template #default="{ row }">
            <span :class="tag({ type: SCHEMA_DIFF_TAG[row.category] ?? 'info' })">{{ SCHEMA_DIFF_LABEL[row.category] ?? row.category }}</span>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="sql" label="语句" min-width="500" show-overflow-tooltip>
          <template #default="{ row }">
            <code class="text-xs break-all">{{ row.sql }}</code>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </template>
  </div>
</template>

<script setup>
import { ref, reactive, computed, watch, onMounted, onUnmounted, nextTick } from 'vue'
import { ArrowDown } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApis from '@/admin/libs/http_api.js'
import { hasRole } from '@/admin/libs/permission.js'
import GoMemoryPanel from './go_memory_panel.vue'
import { echarts, getChartColors, chartDarkMode } from '@/shared/libs/echarts.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { formatDateTime, formatUtc } from '@/shared/libs/lib.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { copyToClipboard as copyToClipboardShared } from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本页两张表无 tooltip / 二次确认，故不挂 TablePopperHost
const { btn, tag } = useTablePopper(computed(() => appStore.size))

// 表列表的动作委托（该表只有这一个动作）
const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'trend') showTrend(row.tableName)
}

const viewMode = ref('tables')
const loading = ref(false)

// 复制到剪贴板（qadmin libs 无封装，内联实现）
// [人工决策-2026-08-05 10:52:31] 复制收口到 admin/libs/modal.js 的 copyToClipboard(底层 shared/libs/clipboard.js):
// 原先此处裸调 navigator.clipboard.writeText, 无 execCommand 兜底、不识别内嵌页权限失败
const copyToClipboard = (text) => copyToClipboardShared(text, { silent: true })

// ========== 数据库: 表列表 ==========
const tables = ref([])
const tableLoading = ref(false)
const searchText = ref('')

const filteredTables = computed(() => {
  if (!searchText.value) return tables.value
  const kw = searchText.value.toLowerCase()
  return tables.value.filter(t => t.tableName.toLowerCase().includes(kw) || (t.tableComment && t.tableComment.toLowerCase().includes(kw)))
})

const loadTables = async () => {
  tableLoading.value = true
  const res = await httpApis.getDbTablesApi()
  tableLoading.value = false
  if (!res) return
  tables.value = res.data ?? []
}

// ========== 数据库: 趋势 ==========
const trendVisible = ref(false)
const trendTableName = ref('')
const trendDays = ref(7)
const trendNoData = ref(false)
const trendChartRef = ref(null)
let trendChart = null

const showTrend = (name) => {
  trendTableName.value = name
  trendDays.value = 7
  trendNoData.value = false
  trendVisible.value = true
  nextTick(() => loadTrend())
}

const loadTrend = async () => {
  const res = await httpApis.getMonTableSizeTrendApi(trendTableName.value, trendDays.value)
  if (!res) return
  const data = res.data ?? []
  nextTick(() => renderTrendChart(data))
}

const renderTrendChart = (data) => {
  if (!data.length) { trendNoData.value = true; return }
  trendNoData.value = false
  // v-if 从提示文案切回图表容器后需要等 DOM 挂载
  nextTick(() => {
    if (!trendChartRef.value) return
    trendChart?.dispose()
    trendChart = echarts.init(trendChartRef.value)
    const xData = data.map((d) => formatUtc(d.snapshotAt, 'MM-dd HH:mm'))
    const { textColor, gridColor } = getChartColors()
    trendChart.setOption({
      tooltip: { trigger: 'axis' },
      legend: { data: ['数据', '索引', '行数'], top: 0, textStyle: { color: textColor } },
      grid: { top: 36, right: 60, bottom: 24, left: 60 },
      xAxis: { type: 'category', data: xData, axisLabel: { fontSize: 11, color: textColor } },
      yAxis: [
        { type: 'value', name: 'MB', axisLabel: { fontSize: 11, color: textColor }, splitLine: { lineStyle: { color: gridColor } } },
        { type: 'value', name: '行数', axisLabel: { fontSize: 11, color: textColor }, splitLine: { show: false } },
      ],
      series: [
        { name: '数据', type: 'line', data: data.map((d) => Number(d.dataSizeMb)), itemStyle: { color: '#3b82f6' }, smooth: true },
        { name: '索引', type: 'line', data: data.map((d) => Number(d.indexSizeMb)), itemStyle: { color: '#f59e0b' }, smooth: true },
        { name: '行数', type: 'line', yAxisIndex: 1, data: data.map((d) => Number(d.tableRows)), itemStyle: { color: '#10b981' }, smooth: true },
      ],
    })
  })
}

const disposeTrendChart = () => { trendChart?.dispose(); trendChart = null }

// ========== 数据库: 详情抽屉 ==========
const drawerVisible = ref(false)
const currentTable = ref('')
const activeTab = ref('columns')
let detailVersion = 0

const dbColumns = ref([])
const columnsLoading = ref(false)
const indexes = ref([])
const indexesLoading = ref(false)
const createSql = ref('')

const tableData = ref({ columns: [], rows: [], total: 0 })
const dataTableRef = ref()
const dataLoading = ref(false)
const quickId = ref('')
let dataLoaded = false

const dataQuery = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('monitor:database', 100),
  orderByColumn: '',
  isAsc: '',
  filterColumn: '',
  filterValue: '',
  filterMode: '',
})

const resetDataQuery = () => {
  dataQuery.pageNum = 1
  dataQuery.pageSize = pagePref.initPageSize('monitor:database', 100)
  dataQuery.orderByColumn = ''
  dataQuery.isAsc = ''
  dataQuery.filterColumn = ''
  dataQuery.filterValue = ''
  dataQuery.filterMode = ''
  quickId.value = ''
  dataLoaded = false
}

const resetDetail = () => {
  dbColumns.value = []
  indexes.value = []
  tableData.value = { columns: [], rows: [], total: 0 }
  createSql.value = ''
  fullInfoLoading.value = false
  resetDataQuery()
  rowDetailVisible.value = false
  cellPreviewVisible.value = false
}

const openDetail = (row) => {
  currentTable.value = row.tableName
  activeTab.value = 'columns'
  resetDetail()
  detailVersion++
  drawerVisible.value = true
  loadColumns()
}

const onTabChange = (tab) => {
  if (tab === 'columns' && !dbColumns.value.length) loadColumns()
  if (tab === 'indexes' && !indexes.value.length) loadIndexes()
  if (tab === 'data' && !dataLoaded) loadData()
  if (tab === 'createSql' && !createSql.value) loadCreateSql()
}

const loadColumns = async () => {
  columnsLoading.value = true
  const v = detailVersion
  const res = await httpApis.getDbColumnsApi(currentTable.value)
  columnsLoading.value = false
  if (v !== detailVersion) return
  if (res) dbColumns.value = res.data
}

const loadIndexes = async () => {
  indexesLoading.value = true
  const v = detailVersion
  const res = await httpApis.getDbIndexesApi(currentTable.value)
  indexesLoading.value = false
  if (v !== detailVersion) return
  if (res) indexes.value = res.data
}

const loadData = async () => {
  dataLoading.value = true
  const v = detailVersion
  const params = { ...dataQuery }
  if (!params.filterColumn) { delete params.filterColumn; delete params.filterValue; delete params.filterMode }
  if (!params.filterMode) delete params.filterMode
  if (!params.orderByColumn) { delete params.orderByColumn; delete params.isAsc }
  const res = await httpApis.getDbDataApi(currentTable.value, params)
  dataLoading.value = false
  if (v !== detailVersion) return
  if (res) {
    tableData.value = { columns: res.data.columns, rows: res.data.rows, total: res.data.total }
    dataLoaded = true
  }
}

const handleDataSortChange = ({ prop, order }) => {
  dataQuery.orderByColumn = order ? prop : ''
  dataQuery.isAsc = order || ''
  dataQuery.pageNum = 1
  return loadData()
}

const handleDataQuery = () => {
  dataQuery.filterMode = ''
  dataQuery.pageNum = 1
  loadData()
}

const handleDataReset = () => {
  resetDataQuery()
  dataTableRef.value?.clearSort()
  loadData()
}

const onFilterColumnChange = () => { dataQuery.filterValue = '' }

const handleQuickId = () => {
  if (!quickId.value) return
  const pkCols = dbColumns.value.filter(c => c.columnKey === 'PRI')
  if (pkCols.length === 0) { ElMessage.warning('该表没有主键列，无法使用 ID 跳转'); return }
  if (pkCols.length > 1) { ElMessage.warning('该表是复合主键，不支持 ID 跳转'); return }
  dataQuery.filterColumn = pkCols[0].columnName
  dataQuery.filterValue = quickId.value
  dataQuery.filterMode = 'exact'
  dataQuery.pageNum = 1
  loadData()
}

const loadCreateSql = async () => {
  const v = detailVersion
  const res = await httpApis.getDbCreateSqlApi(currentTable.value)
  if (v !== detailVersion) return
  if (res) createSql.value = res.data.createSql
}

// ========== 数据库: 单元格预览 / 行详情 ==========
const cellPreviewVisible = ref(false)
const cellPreviewTitle = ref('')
const cellPreviewContent = ref('')

const isJsonOrLong = (val) => {
  if (val === null || val === undefined) return false
  const str = String(val)
  return str.length > 100 || str.startsWith('{') || str.startsWith('[')
}

const truncateText = (val) => {
  const str = String(val)
  return str.length > 80 ? str.slice(0, 80) + '...' : str
}

const previewCell = (colName, val) => {
  cellPreviewTitle.value = colName
  let content = String(val)
  try { const parsed = JSON.parse(content); content = JSON.stringify(parsed, null, 2) } catch {}
  cellPreviewContent.value = content
  cellPreviewVisible.value = true
}

const rowDetailVisible = ref(false)
const rowDetailData = ref([])

const openRowDetail = (row) => {
  rowDetailData.value = tableData.value.columns.map(col => ({ column: col, value: row[col] }))
  rowDetailVisible.value = true
}

// ========== 数据库: 导出 ==========
const handleExport = (format) => {
  const cols = tableData.value.columns
  const rows = tableData.value.rows
  if (!rows.length) return

  let content, filename, type
  if (format === 'json') {
    content = JSON.stringify(rows, null, 2)
    filename = `${currentTable.value}.json`
    type = 'application/json'
  } else {
    const escape = (v) => {
      const str = String(v ?? '')
      return str.includes(',') || str.includes('"') || str.includes('\n') ? `"${str.replace(/"/g, '""')}"` : str
    }
    const lines = [cols.join(',')]
    for (const row of rows) lines.push(cols.map(c => escape(row[c])).join(','))
    content = '﻿' + lines.join('\n')
    filename = `${currentTable.value}.csv`
    type = 'text/csv'
  }
  const blob = new Blob([content], { type })
  const url = URL.createObjectURL(blob)
  const a = document.createElement('a')
  a.href = url
  a.download = filename
  a.click()
  URL.revokeObjectURL(url)
}

// ========== 数据库: 复制 ==========
const toTextTable = (headers, rows) => {
  const lines = [headers.join(' | '), headers.map(h => '-'.repeat(h.length)).join(' | ')]
  for (const row of rows) lines.push(headers.map(h => String(row[h] ?? '')).join(' | '))
  return lines.join('\n')
}

const copyAllTables = () => {
  const displayHeaders = ['表名', '引擎', '行数', '数据量', '索引量', '自增值', '注释']
  const rows = tables.value.map(t => ({
    表名: t.tableName, 引擎: t.engine, 行数: t.tableRows,
    数据量: formatSize(t.dataLength), 索引量: formatSize(t.indexLength),
    自增值: t.autoIncrement, 注释: t.tableComment,
  }))
  copyToClipboard(toTextTable(displayHeaders, rows))
}

const copyColumns = () => {
  const displayHeaders = ['列名', '类型', '可空', '默认值', 'Key', 'Extra', '注释']
  const rows = dbColumns.value.map(c => ({
    列名: c.columnName, 类型: c.columnType, 可空: c.isNullable,
    默认值: c.columnDefault, Key: c.columnKey, Extra: c.extra, 注释: c.columnComment,
  }))
  copyToClipboard(`Table: ${currentTable.value}\n${toTextTable(displayHeaders, rows)}`)
}

const copyIndexes = () => {
  const displayHeaders = ['索引名', '列名', '唯一', '类型', '序号', '基数']
  const rows = indexes.value.map(i => ({
    索引名: i.Key_name, 列名: i.Column_name, 唯一: i.Non_unique === 0 ? 'YES' : 'NO',
    类型: i.Index_type, 序号: i.Seq_in_index, 基数: i.Cardinality,
  }))
  copyToClipboard(`Table: ${currentTable.value} (Indexes)\n${toTextTable(displayHeaders, rows)}`)
}

const copyData = () => {
  const cols = tableData.value.columns
  const rows = tableData.value.rows
  const lines = [cols.join(' | '), cols.map(c => '-'.repeat(c.length)).join(' | ')]
  for (const row of rows) lines.push(cols.map(c => String(row[c] ?? '')).join(' | '))
  copyToClipboard(`Table: ${currentTable.value} (第 ${dataQuery.pageNum} 页, ${rows.length} 行 / ${tableData.value.total} 总行)\n${lines.join('\n')}`)
}

const copyCreateSql = () => { copyToClipboard(createSql.value) }

const fullInfoLoading = ref(false)
const copyFullInfo = async () => {
  fullInfoLoading.value = true
  const v = detailVersion
  const name = currentTable.value
  const results = await Promise.all([
    httpApis.getDbColumnsApi(name),
    httpApis.getDbIndexesApi(name),
    httpApis.getDbCreateSqlApi(name),
  ])
  if (v !== detailVersion) return
  fullInfoLoading.value = false
  const [colRes, idxRes, sqlRes] = results
  if (!colRes || !idxRes || !sqlRes) return
  const colHeaders = ['列名', '类型', '可空', '默认值', 'Key', 'Extra', '注释']
  const colRows = colRes.data.map(c => ({ 列名: c.columnName, 类型: c.columnType, 可空: c.isNullable, 默认值: c.columnDefault, Key: c.columnKey, Extra: c.extra, 注释: c.columnComment }))
  const idxHeaders = ['索引名', '列名', '唯一', '类型']
  const idxRows = idxRes.data.map(i => ({ 索引名: i.Key_name, 列名: i.Column_name, 唯一: i.Non_unique === 0 ? 'YES' : 'NO', 类型: i.Index_type }))
  const parts = [
    `## Table: ${name}`, '',
    '### 列信息', toTextTable(colHeaders, colRows), '',
    '### 索引', toTextTable(idxHeaders, idxRows), '',
    '### 建表语句', '```sql', sqlRes.data.createSql, '```',
  ]
  copyToClipboard(parts.join('\n'))
}

// ========== Redis 内存 ==========
const redisSnapshot = ref(null)
const redisHistory = ref([])
const redisLoading = ref(false)
const redisChartRef = ref(null)
let redisChart = null

// ========== 结构漂移（init.sql vs 库） ==========

const schemaDiff = ref(null)

// 语句危险度 → 标签样式/文案，与后端 classifyMysqlStatement 的分类一一对应
const SCHEMA_DIFF_TAG = { safe: 'success', dangerous: 'danger', dml: 'warning', select: 'info', script: 'info', other: 'info' }
const SCHEMA_DIFF_LABEL = { safe: '安全新增', dangerous: '危险', dml: '数据变更', select: '查询', script: '脚本', other: '其他' }

const loadSchemaDiff = async () => {
  loading.value = true
  const res = await httpApis.getDbSchemaDiffApi()
  loading.value = false
  if (res?.code !== 200 || !res.data) return
  schemaDiff.value = res.data
}

const copySchemaDiff = () => {
  const text = (schemaDiff.value?.statements ?? []).map((item) => item.sql.endsWith(';') ? item.sql : item.sql + ';').join('\n')
  if (text) copyToClipboardShared(text, { silent: true })
}

const loadRedisMemory = async () => {
  redisLoading.value = true
  const [snapRes, histRes] = await Promise.all([
    httpApis.getMonRedisMemoryApi(),
    httpApis.getMonRedisMemoryHistoryApi(48),
  ])
  redisLoading.value = false
  if (!snapRes || !histRes) return
  redisSnapshot.value = snapRes.data
  redisHistory.value = histRes.data ?? []
  nextTick(() => renderRedisChart())
}

const renderRedisChart = () => {
  if (!redisChartRef.value || redisHistory.value.length < 2) return
  redisChart?.dispose()
  redisChart = echarts.init(redisChartRef.value)
  const sorted = [...redisHistory.value].reverse()
  const xData = sorted.map((d) => formatUtc(d.snapshotAt, 'MM-dd HH:mm'))
  const { textColor, gridColor } = getChartColors()
  redisChart.setOption({
    tooltip: { trigger: 'axis' },
    legend: { data: ['内存 (MB)', 'Key 数'], top: 0, textStyle: { color: textColor } },
    grid: { top: 36, right: 60, bottom: 24, left: 60 },
    xAxis: { type: 'category', data: xData, axisLabel: { fontSize: 11, color: textColor } },
    yAxis: [
      { type: 'value', name: 'MB', axisLabel: { fontSize: 11, color: textColor }, splitLine: { lineStyle: { color: gridColor } } },
      { type: 'value', name: 'Key 数', axisLabel: { fontSize: 11, color: textColor }, splitLine: { show: false } },
    ],
    series: [
      { name: '内存 (MB)', type: 'line', data: sorted.map((d) => (d.usedMemory / 1024 / 1024).toFixed(1)), itemStyle: { color: '#ef4444' }, smooth: true, areaStyle: { opacity: 0.1 } },
      { name: 'Key 数', type: 'line', yAxisIndex: 1, data: sorted.map((d) => d.totalKeys), itemStyle: { color: '#3b82f6' }, smooth: true },
    ],
  })
}

// ========== 通用 ==========
const formatTime = (t) => formatDateTime(t)
const formatNum = (n) => Number(n).toLocaleString()
const formatSize = (bytes) => {
  const n = Number(bytes)
  if (!n || !isFinite(n)) return '0'
  if (n < 1024) return n + ' B'
  if (n < 1024 * 1024) return (n / 1024).toFixed(1) + ' KB'
  return (n / 1024 / 1024).toFixed(1) + ' MB'
}
const formatBytes = (bytes) => {
  if (bytes < 1024) return bytes + ' B'
  if (bytes < 1048576) return (bytes / 1024).toFixed(1) + ' KB'
  return (bytes / 1048576).toFixed(1) + ' MB'
}

const refresh = () => {
  if (viewMode.value === 'go_memory') return
  if (viewMode.value === 'tables') loadTables()
  else if (viewMode.value === 'schemaDiff') loadSchemaDiff()
  else loadRedisMemory()
}

watch(viewMode, (v) => {
  if (v === 'tables') {
    if (!tables.value.length) loadTables()
    if (redisChart) { redisChart.dispose(); redisChart = null }
  }
  if (v === 'redis') {
    if (!redisSnapshot.value) loadRedisMemory()
    else nextTick(renderRedisChart)
  }
  // 结构漂移读取基线及 information_schema，只在首次进入时拉，之后靠「刷新」按钮
  if (v === 'schemaDiff' && !schemaDiff.value) loadSchemaDiff()
})

watch(chartDarkMode, () => {
  if (trendChart && trendVisible.value) { disposeTrendChart(); loadTrend() }
  if (redisChart && viewMode.value === 'redis') { redisChart.dispose(); redisChart = null; renderRedisChart() }
})

const handleResize = () => { redisChart?.resize(); trendChart?.resize() }
onMounted(() => { loadTables(); window.addEventListener('resize', handleResize) })
onUnmounted(() => { window.removeEventListener('resize', handleResize); trendChart?.dispose(); redisChart?.dispose() })
</script>
