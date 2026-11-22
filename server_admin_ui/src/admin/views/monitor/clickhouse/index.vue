<template>
  <div class="app-container">
    <!-- 工具栏 -->
    <div class="mb-4 flex flex-wrap gap-2 items-center">
      <el-radio-group v-model="viewMode">
        <el-radio-button value="tables">表概览</el-radio-button>
        <el-radio-button value="ddl">DDL 管理</el-radio-button>
      </el-radio-group>
      <el-button @click="refresh" :loading="loading">刷新</el-button>
    </div>

    <!-- 表概览 -->
    <template v-if="viewMode === 'tables'">
      <div class="mb-2 flex flex-wrap gap-2 items-center">
        <el-input v-model="searchText" placeholder="搜索表名" clearable prefix-icon="Search" style="width: calc(240px * var(--admin-field-scale))" />
        <el-button icon="CopyDocument" @click="copyAllTables">复制全部表信息</el-button>
      </div>
      <div v-if="tables.length" class="mb-2 text-sm text-gray-500">
        共 {{ tables.length }} 张表，磁盘总量 {{ formatSize(tables.reduce((s, t) => s + (t.diskBytes || 0), 0)) }}
      </div>

      <VirtualTable :fit="false" ref="tableRef" :data="filteredTables" v-loading="tableLoading" border @row-click="openDetail"
        highlight-current-row class="cursor-pointer"
        :height="tableMaxHeight" row-key="tableName"
        :default-sort="{ prop: 'tableName', order: 'ascending' }">
        <VirtualTableColumn label="表名" prop="tableName" min-width="280" sortable show-overflow-tooltip />
        <VirtualTableColumn label="引擎" prop="engine" width="180" sortable show-overflow-tooltip />
        <VirtualTableColumn label="行数" width="120" align="right" sortable :sort-method="(a, b) => a.activeRows - b.activeRows">
          <template #default="{ row }">{{ formatNum(row.activeRows) }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="磁盘大小" width="120" align="right" sortable :sort-method="(a, b) => a.diskBytes - b.diskBytes">
          <template #default="{ row }">{{ formatSize(row.diskBytes) }}</template>
        </VirtualTableColumn>
        <VirtualTableColumn label="分区数" prop="partitionCount" width="90" align="right" sortable  show-overflow-tooltip/>
        <VirtualTableColumn label="排序键" prop="sortingKey" min-width="200" show-overflow-tooltip />
        <VirtualTableColumn label="修改时间" width="210">
          <template #default="{ row }">{{ formatDateTime(row.metadataModificationTime) }}</template>
        </VirtualTableColumn>
      </VirtualTable>

      <!-- 详情抽屉 -->
      <el-drawer v-model="drawerVisible" :title="currentTable" size="70%" destroy-on-close>
        <div class="mb-3">
          <el-button icon="CopyDocument" @click="copyFullInfo" :loading="fullInfoLoading">复制完整信息 (给 AI)</el-button>
        </div>
        <el-tabs v-model="activeTab" @tab-change="onTabChange">
          <el-tab-pane label="列信息" name="columns">
            <el-button class="mb-2" icon="CopyDocument" @click="copyColumns">复制列信息</el-button>
            <VirtualTable v-loading="columnsLoading" :data="chColumns" max-height="min(400px, 50dvh)">
              <VirtualTableColumn label="列名" prop="columnName" width="200"  show-overflow-tooltip/>
              <VirtualTableColumn label="类型" prop="columnType" width="220"  show-overflow-tooltip/>
              <VirtualTableColumn label="默认类型" prop="defaultKind" width="100"  show-overflow-tooltip/>
              <VirtualTableColumn label="默认表达式" prop="defaultExpression" min-width="200" show-overflow-tooltip />
              <VirtualTableColumn label="排序键" width="80" align="center">
                <template #default="{ row }">{{ row.isInSortingKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="主键" width="80" align="center">
                <template #default="{ row }">{{ row.isInPrimaryKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="分区键" width="80" align="center">
                <template #default="{ row }">{{ row.isInPartitionKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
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
              @pagination="loadData" :auto-scroll="false" storage-key="monitor:clickhouse" />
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

    <!-- DDL 管理 -->
    <template v-if="viewMode === 'ddl'">
      <div class="mb-4 flex flex-wrap gap-2 items-center">
        <el-button type="primary" @click="loadSchemaDiff" :loading="diffLoading">Schema 检查</el-button>
        <el-button @click="loadSchemaSnapshot" :loading="snapshotLoading">Schema 快照</el-button>
        <el-popconfirm v-if="hasPermiOr(['monitor:clickhouse:ddl'])" :title="`将在 ${ddlDatabase || 'ClickHouse'} 库执行 clickhouse_ddl.sql 中属于当前库的 DDL 语句（幂等操作）`" width="340" confirm-button-text="执行" @confirm="handleExecuteDdl">
          <template #reference>
            <el-button type="warning" :loading="ddlExecuting">执行 DDL</el-button>
          </template>
        </el-popconfirm>
        <span v-if="ddlDatabase" class="text-sm text-gray-500">当前库: {{ ddlDatabase }}</span>
      </div>

      <!-- DDL 执行结果 -->
      <el-alert v-if="ddlResult" :type="ddlResult.errors.length ? 'warning' : 'success'" :closable="true" class="mb-4" @close="ddlResult = null">
        <template #title>
          DDL 执行完成: 共 {{ ddlResult.total }} 条, 执行 {{ ddlResult.executed }} 条, 跳过 {{ ddlResult.skipped }} 条, 错误 {{ ddlResult.errors.length }} 条
        </template>
        <template v-if="ddlResult.warnings?.length || ddlResult.errors.length" #default>
          <div v-for="(warn, i) in (ddlResult.warnings || [])" :key="'w' + i" class="mt-1 text-sm text-orange-600">{{ warn }}</div>
          <div v-for="(err, i) in ddlResult.errors" :key="'e' + i" class="mt-2 text-sm">
            <div class="text-red-600">{{ err.error }}</div>
            <pre class="text-sm text-gray-500 mt-1">{{ err.sql }}</pre>
          </div>
        </template>
      </el-alert>

      <!-- Schema Diff 结果 -->
      <template v-if="ddlSubView === 'diff' && schemaDiff">
        <div class="mb-2 flex items-center gap-2">
          <span class="text-sm text-gray-500">{{ schemaDiff.database }} 库 Schema 检查结果</span>
          <el-button @click="ddlSubView = ''">关闭</el-button>
        </div>
        <div v-if="diffSummary.missing === 0 && diffSummary.drift === 0 && mvSummary.missing === 0 && mvSummary.drift === 0 && schemaDiff.unexpectedTables.length === 0 && !schemaDiff.unexpectedMvs?.length"
          class="mb-3 p-3 bg-green-50 dark:bg-green-900/20 rounded text-sm text-green-700 dark:text-green-400">
          所有表和物化视图结构与 DDL 文件一致
        </div>
        <div v-else class="mb-3 p-3 bg-orange-50 dark:bg-orange-900/20 rounded text-sm text-orange-700 dark:text-orange-400">
          表: 缺失 {{ diffSummary.missing }}, 漂移 {{ diffSummary.drift }}, 一致 {{ diffSummary.ok }}
          <span v-if="mvSummary.total">&nbsp;| 物化视图: 缺失 {{ mvSummary.missing }}, 漂移 {{ mvSummary.drift }}, 一致 {{ mvSummary.ok }}</span>
          <span v-if="schemaDiff.unexpectedTables.length">&nbsp;| DDL 外的表: {{ schemaDiff.unexpectedTables.join(', ') }}</span>
          <span v-if="schemaDiff.unexpectedMvs?.length">&nbsp;| DDL 外的视图: {{ schemaDiff.unexpectedMvs.join(', ') }}</span>
        </div>

        <VirtualTable ref="diffTableRef" :data="schemaDiff.diffs" border row-key="tableName" :max-height="diffTableMaxHeight">
          <VirtualTableColumn type="expand">
            <template #default="{ row }">
              <div class="p-4" v-if="row.status !== 'ok'">
                <template v-if="row.missingColumns.length">
                  <h4 class="text-sm font-semibold mb-1 text-red-600">缺失列</h4>
                  <div v-for="col in row.missingColumns" :key="col.name" class="text-sm ml-2">{{ col.name }} ({{ col.type }})</div>
                </template>
                <template v-if="row.typeChanges.length">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">类型不匹配</h4>
                  <div v-for="col in row.typeChanges" :key="col.name" class="text-sm ml-2">
                    {{ col.name }}: 期望 {{ col.expected }}, 实际 {{ col.actual }}
                  </div>
                </template>
                <template v-if="row.defaultChanges?.length">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">默认值不匹配</h4>
                  <div v-for="col in row.defaultChanges" :key="col.name" class="text-sm ml-2">
                    {{ col.name }}: 期望 {{ col.expected }}, 实际 {{ col.actual }}
                  </div>
                </template>
                <template v-if="row.engineDiff">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">引擎不匹配</h4>
                  <div class="text-sm ml-2">期望 {{ row.engineDiff.expected }}, 实际 {{ row.engineDiff.actual }}</div>
                </template>
                <template v-if="row.sortingKeyDiff">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">排序键不匹配</h4>
                  <div class="text-sm ml-2">期望 {{ row.sortingKeyDiff.expected }}, 实际 {{ row.sortingKeyDiff.actual }}</div>
                </template>
                <template v-if="row.partitionKeyDiff">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">分区键不匹配</h4>
                  <div class="text-sm ml-2">期望 {{ row.partitionKeyDiff.expected }}, 实际 {{ row.partitionKeyDiff.actual }}</div>
                </template>
                <template v-if="row.ttlDiff">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-orange-600">TTL 不匹配</h4>
                  <div class="text-sm ml-2">期望 {{ row.ttlDiff.expected }}, 实际 {{ row.ttlDiff.actual }}</div>
                </template>
                <template v-if="row.extraColumns.length">
                  <h4 class="text-sm font-semibold mb-1 mt-2 text-gray-500">DDL 外的额外列</h4>
                  <div class="text-sm ml-2 text-gray-500">{{ row.extraColumns.join(', ') }}</div>
                </template>
              </div>
              <div v-else class="p-4 text-sm text-gray-500">
                结构一致, {{ row.extraColumns.length ? '额外列: ' + row.extraColumns.join(', ') : '无额外列' }}
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="表名" prop="tableName" min-width="280" show-overflow-tooltip />
          <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
          <VirtualTableColumn label="状态" width="100" align="center">
            <template #default="{ row }">
              <span :class="tag({ type: row.status === 'ok' ? 'success' : row.status === 'missing' ? 'danger' : 'warning' })">
                {{ row.status === 'ok' ? '一致' : row.status === 'missing' ? '缺失' : '漂移' }}
              </span>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="缺失列" width="80" align="right">
            <template #default="{ row }">{{ row.missingColumns.length || '' }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="类型变更" width="80" align="right">
            <template #default="{ row }">{{ row.typeChanges.length || '' }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="默认值" width="80" align="right">
            <template #default="{ row }">{{ row.defaultChanges?.length || '' }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="额外列" width="80" align="right">
            <template #default="{ row }">{{ row.extraColumns.length || '' }}</template>
          </VirtualTableColumn>
        </VirtualTable>

        <!-- 物化视图 diff -->
        <template v-if="schemaDiff.mvDiffs?.length">
          <h4 class="text-sm font-semibold mt-4 mb-2">物化视图</h4>
          <VirtualTable :data="schemaDiff.mvDiffs" border max-height="min(400px, 50dvh)">
            <VirtualTableColumn label="视图名" prop="name" min-width="280"  show-overflow-tooltip/>
            <!-- 纯展示标签用 span + tag()，同上 -->
            <VirtualTableColumn label="状态" width="100" align="center">
              <template #default="{ row }">
                <span :class="tag({ type: row.status === 'ok' ? 'success' : row.status === 'missing' ? 'danger' : 'warning' })">
                  {{ row.status === 'ok' ? '一致' : row.status === 'missing' ? '缺失' : '漂移' }}
                </span>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="差异详情" min-width="400">
              <template #default="{ row }">
                <div v-if="row.toTableDiff" class="text-orange-600 text-sm">
                  TO 目标表: 期望 {{ row.toTableDiff.expected }}, 实际 {{ row.toTableDiff.actual }}
                </div>
                <div v-if="row.selectDiff" class="text-orange-600 text-sm mt-1">
                  SELECT 内容不一致
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </template>
      </template>

      <!-- Schema 快照 -->
      <template v-if="ddlSubView === 'snapshot' && schemaSnapshot">
        <div class="mb-2 flex items-center gap-2">
          <span class="text-sm text-gray-500">{{ schemaSnapshot.database }} 库, 共 {{ schemaSnapshot.tables.length }} 张表</span>
          <el-button icon="CopyDocument" @click="copyAllSchema">复制全部 Schema</el-button>
          <el-button @click="ddlSubView = ''">关闭</el-button>
        </div>
        <VirtualTable :fit="false" ref="snapshotTableRef" :data="schemaSnapshot.tables" border row-key="tableName" :max-height="snapshotTableMaxHeight">
          <VirtualTableColumn type="expand">
            <template #default="{ row }">
              <div class="p-4">
                <h4 class="text-sm font-semibold mb-2">列信息 ({{ row.columns.length }} 列)</h4>
                <VirtualTable :data="row.columns" border class="mb-4" max-height="min(400px, 50dvh)">
                  <VirtualTableColumn label="列名" prop="name" width="200"  show-overflow-tooltip/>
                  <VirtualTableColumn label="类型" prop="type" width="220"  show-overflow-tooltip/>
                  <VirtualTableColumn label="默认类型" prop="defaultKind" width="100"  show-overflow-tooltip/>
                  <VirtualTableColumn label="默认表达式" prop="defaultExpression" min-width="200" show-overflow-tooltip />
                </VirtualTable>
                <h4 class="text-sm font-semibold mb-2">建表语句</h4>
                <pre class="bg-gray-50 dark:bg-gray-800 p-3 rounded text-sm overflow-auto max-h-400px whitespace-pre-wrap">{{ row.createTableSql }}</pre>
                <!-- 纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
                <div class="mt-2" @click="onSnapshotActionClick($event, row)">
                  <button type="button" :class="btn()" data-act="copySchemaTable"><el-icon><CopyDocument /></el-icon><span>复制该表信息</span></button>
                </div>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="表名" prop="tableName" min-width="280" show-overflow-tooltip />
          <VirtualTableColumn label="引擎" prop="engineFull" width="240" show-overflow-tooltip />
          <VirtualTableColumn label="分区" prop="partitionKey" width="180" show-overflow-tooltip />
          <VirtualTableColumn label="排序键" prop="sortingKey" min-width="200" show-overflow-tooltip />
          <VirtualTableColumn label="TTL" prop="ttlExpression" width="240" show-overflow-tooltip />
          <VirtualTableColumn label="列数" width="80" align="right">
            <template #default="{ row }">{{ row.columns.length }}</template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>

      <!-- DDL 文件内容 -->
      <template v-if="!ddlSubView && ddlContent">
        <div class="mb-2 flex items-center gap-2">
          <h4 class="text-sm font-semibold">clickhouse_ddl.sql</h4>
          <el-button icon="CopyDocument" @click="copyDdlContent">复制</el-button>
        </div>
        <pre class="bg-gray-50 dark:bg-gray-800 p-4 rounded text-sm overflow-auto max-h-600px whitespace-pre-wrap">{{ ddlContent }}</pre>
      </template>
    </template>
  </div>
</template>

<script setup>
import { ref, reactive, computed, onMounted } from 'vue'
import { ArrowDown } from '@element-plus/icons-vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApis from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { copyToClipboard as copyToClipboardShared } from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本页三张表无 tooltip / 行级二次确认（执行 DDL 的 popconfirm 在工具栏，不随行数增长），故不挂 TablePopperHost
const { btn, tag } = useTablePopper(computed(() => appStore.size))

// Schema 快照表展开区的动作委托（该表只有这一个动作）
const onSnapshotActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'copySchemaTable') copySchemaTable(row)
}

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const diffTableRef = ref(null)
const diffTableMaxHeight = useTableMaxHeight(diffTableRef)
const snapshotTableRef = ref(null)
const snapshotTableMaxHeight = useTableMaxHeight(snapshotTableRef)

const viewMode = ref('tables')
const loading = ref(false)

// [人工决策-2026-08-05 10:52:31] 复制收口到 admin/libs/modal.js 的 copyToClipboard(底层 shared/libs/clipboard.js):
// 原先此处裸调 navigator.clipboard.writeText, 无 execCommand 兜底、不识别内嵌页权限失败
const copyToClipboard = (text) => copyToClipboardShared(text, { silent: true })

// ========== 表概览 ==========
const tables = ref([])
const tableLoading = ref(false)
const searchText = ref('')

const filteredTables = computed(() => {
  if (!searchText.value) return tables.value
  const kw = searchText.value.toLowerCase()
  return tables.value.filter(t => t.tableName.toLowerCase().includes(kw))
})

const loadTables = async () => {
  tableLoading.value = true
  const res = await httpApis.getChTablesApi()
  tableLoading.value = false
  if (!res) return
  tables.value = res.data ?? []
}

// ========== 详情抽屉 ==========
const drawerVisible = ref(false)
const currentTable = ref('')
const activeTab = ref('columns')
let detailVersion = 0

const chColumns = ref([])
const columnsLoading = ref(false)
const createSql = ref('')

const tableData = ref({ columns: [], rows: [], total: 0 })
const dataTableRef = ref()
const dataLoading = ref(false)
let dataLoaded = false

const dataQuery = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('monitor:clickhouse', 100),
  orderByColumn: '',
  isAsc: '',
  filterColumn: '',
  filterValue: '',
  filterMode: '',
})

const resetDataQuery = () => {
  dataQuery.pageNum = 1
  dataQuery.pageSize = pagePref.initPageSize('monitor:clickhouse', 100)
  dataQuery.orderByColumn = ''
  dataQuery.isAsc = ''
  dataQuery.filterColumn = ''
  dataQuery.filterValue = ''
  dataQuery.filterMode = ''
  dataLoaded = false
}

const resetDetail = () => {
  chColumns.value = []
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
  if (tab === 'columns' && !chColumns.value.length) loadColumns()
  if (tab === 'data' && !dataLoaded) loadData()
  if (tab === 'createSql' && !createSql.value) loadCreateSql()
}

const loadColumns = async () => {
  columnsLoading.value = true
  const v = detailVersion
  const res = await httpApis.getChColumnsApi(currentTable.value)
  columnsLoading.value = false
  if (v !== detailVersion) return
  if (res) chColumns.value = res.data
}

const loadData = async () => {
  dataLoading.value = true
  const v = detailVersion
  const params = { ...dataQuery }
  if (!params.filterColumn) { delete params.filterColumn; delete params.filterValue; delete params.filterMode }
  if (!params.filterMode) delete params.filterMode
  if (!params.orderByColumn) { delete params.orderByColumn; delete params.isAsc }
  const res = await httpApis.getChDataApi(currentTable.value, params)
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

const loadCreateSql = async () => {
  const v = detailVersion
  const res = await httpApis.getChCreateSqlApi(currentTable.value)
  if (v !== detailVersion) return
  if (res) createSql.value = res.data.createSql
}

// ========== 单元格预览 / 行详情 ==========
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

// ========== 导出 ==========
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

// ========== 复制 ==========
const toTextTable = (headers, rows) => {
  const lines = [headers.join(' | '), headers.map(h => '-'.repeat(h.length)).join(' | ')]
  for (const row of rows) lines.push(headers.map(h => String(row[h] ?? '')).join(' | '))
  return lines.join('\n')
}

const copyAllTables = () => {
  const displayHeaders = ['表名', '引擎', '行数', '磁盘大小', '分区数', '排序键']
  const rows = tables.value.map(t => ({
    表名: t.tableName, 引擎: t.engine, 行数: t.activeRows,
    磁盘大小: formatSize(t.diskBytes), 分区数: t.partitionCount, 排序键: t.sortingKey,
  }))
  copyToClipboard(toTextTable(displayHeaders, rows))
}

const copyColumns = () => {
  const displayHeaders = ['列名', '类型', '默认类型', '默认表达式', '排序键', '主键', '分区键']
  const rows = chColumns.value.map(c => ({
    列名: c.columnName, 类型: c.columnType, 默认类型: c.defaultKind,
    默认表达式: c.defaultExpression, 排序键: c.isInSortingKey ? 'Y' : '',
    主键: c.isInPrimaryKey ? 'Y' : '', 分区键: c.isInPartitionKey ? 'Y' : '',
  }))
  copyToClipboard(`Table: ${currentTable.value}\n${toTextTable(displayHeaders, rows)}`)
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
  const results = await Promise.all([httpApis.getChColumnsApi(name), httpApis.getChCreateSqlApi(name)])
  fullInfoLoading.value = false
  if (v !== detailVersion) return
  const [colRes, sqlRes] = results
  if (!colRes || !sqlRes) return
  const colHeaders = ['列名', '类型', '默认类型', '默认表达式', '排序键', '主键', '分区键']
  const colRows = colRes.data.map(c => ({
    列名: c.columnName, 类型: c.columnType, 默认类型: c.defaultKind,
    默认表达式: c.defaultExpression, 排序键: c.isInSortingKey ? 'Y' : '',
    主键: c.isInPrimaryKey ? 'Y' : '', 分区键: c.isInPartitionKey ? 'Y' : '',
  }))
  const parts = [
    `## Table: ${name} (ClickHouse)`, '',
    '### 列信息', toTextTable(colHeaders, colRows), '',
    '### 建表语句', '```sql', sqlRes.data.createSql, '```',
  ]
  copyToClipboard(parts.join('\n'))
}

// ========== DDL 管理 ==========
const ddlContent = ref('')
const ddlDatabase = ref('')
const ddlResult = ref(null)
const ddlExecuting = ref(false)
const ddlSubView = ref('')

const schemaDiff = ref(null)
const diffLoading = ref(false)
const schemaSnapshot = ref(null)
const snapshotLoading = ref(false)

const diffSummary = computed(() => {
  if (!schemaDiff.value) return { ok: 0, missing: 0, drift: 0 }
  const diffs = schemaDiff.value.diffs
  return {
    ok: diffs.filter(d => d.status === 'ok').length,
    missing: diffs.filter(d => d.status === 'missing').length,
    drift: diffs.filter(d => d.status === 'drift').length,
  }
})

const mvSummary = computed(() => {
  const mvs = schemaDiff.value?.mvDiffs ?? []
  return {
    total: mvs.length,
    ok: mvs.filter(d => d.status === 'ok').length,
    missing: mvs.filter(d => d.status === 'missing').length,
    drift: mvs.filter(d => d.status === 'drift').length,
  }
})

const loadDdlContent = async () => {
  const res = await httpApis.getChDdlContentApi()
  if (!res) return
  ddlContent.value = res.data.content
  ddlDatabase.value = res.data.database
}

// 执行范围的确认在模板 popconfirm 上（气泡里已写明目标库与 DDL 文件名）
const handleExecuteDdl = async () => {
  ddlExecuting.value = true
  ddlResult.value = null
  const res = await httpApis.executeChDdlApi()
  ddlExecuting.value = false
  if (res) ddlResult.value = res.data
}

const loadSchemaDiff = async () => {
  diffLoading.value = true
  const res = await httpApis.getChSchemaDiffApi()
  diffLoading.value = false
  if (res) { schemaDiff.value = res.data; ddlSubView.value = 'diff' }
}

const loadSchemaSnapshot = async () => {
  snapshotLoading.value = true
  const res = await httpApis.getChSchemaSnapshotApi()
  snapshotLoading.value = false
  if (res) { schemaSnapshot.value = res.data; ddlSubView.value = 'snapshot' }
}

const copyDdlContent = () => { copyToClipboard(ddlContent.value) }

const copySchemaTable = (table) => {
  const colHeaders = ['列名', '类型', '默认类型', '默认表达式']
  const colRows = table.columns.map(c => ({
    列名: c.name, 类型: c.type, 默认类型: c.defaultKind, 默认表达式: c.defaultExpression,
  }))
  const parts = [
    `## ${table.tableName}`,
    `Engine: ${table.engineFull}`,
    `Partition: ${table.partitionKey}`,
    `Order: ${table.sortingKey}`,
    table.ttlExpression ? `TTL: ${table.ttlExpression}` : '',
    '', toTextTable(colHeaders, colRows),
    '', '```sql', table.createTableSql, '```',
  ].filter(Boolean)
  copyToClipboard(parts.join('\n'))
}

const copyAllSchema = () => {
  if (!schemaSnapshot.value) return
  const parts = [`# ClickHouse Schema: ${schemaSnapshot.value.database}`, '']
  for (const t of schemaSnapshot.value.tables) {
    const colHeaders = ['列名', '类型', '默认类型', '默认表达式']
    const colRows = t.columns.map(c => ({
      列名: c.name, 类型: c.type, 默认类型: c.defaultKind, 默认表达式: c.defaultExpression,
    }))
    parts.push(
      `## ${t.tableName}`,
      `Engine: ${t.engineFull} | Partition: ${t.partitionKey} | Order: ${t.sortingKey}${t.ttlExpression ? ' | TTL: ' + t.ttlExpression : ''}`,
      toTextTable(colHeaders, colRows), '',
    )
  }
  copyToClipboard(parts.join('\n'))
}

// ========== 通用 ==========
const formatNum = (n) => Number(n).toLocaleString()
const formatSize = (bytes) => {
  const n = Number(bytes)
  if (!n || !isFinite(n)) return '0'
  if (n < 1024) return n + ' B'
  if (n < 1024 * 1024) return (n / 1024).toFixed(1) + ' KB'
  if (n < 1024 * 1024 * 1024) return (n / 1024 / 1024).toFixed(1) + ' MB'
  return (n / 1024 / 1024 / 1024).toFixed(2) + ' GB'
}

const refresh = () => {
  if (viewMode.value === 'tables') loadTables()
  else { loadDdlContent(); ddlSubView.value = '' }
}

onMounted(() => {
  loadTables()
  loadDdlContent()
})
</script>
