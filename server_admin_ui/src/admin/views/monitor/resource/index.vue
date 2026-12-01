<!-- src/views/monitor/resource/index.vue 资源监控（数据库浏览 + Redis 内存） -->
<template>
  <div class="app-container flex flex-col gap-2.5 min-h-0" :class="(viewMode === 'tables' || viewMode === 'schemaDiff') && !isMobile ? 'md:h-full' : ''">
    <AdminFilterBar
      :quick-options="viewQuickOptions"
      :quick-value="viewMode"
      quick-label="视图"
      :show-form="viewMode === 'tables'"
      @quick-change="value => { viewMode = value }"
    >
      <template #headerRight>
        <template v-if="viewMode === 'tables'">
          <span v-if="tables.length" class="text-[var(--el-text-color-secondary)] tabular-nums">
            共 {{ tables.length }} 张表 · 数据总量 {{ formatSize(sumBig(tables, row => row.dataLength)) }}
          </span>
          <el-button icon="CopyDocument" :disabled="!tables.length" @click="copyAllTables">复制全部表信息</el-button>
          <el-button icon="Refresh" :loading="tableLoading" @click="refresh">刷新</el-button>
        </template>
        <template v-else-if="viewMode === 'redis'">
          <el-button icon="Refresh" :loading="redisLoading" @click="refresh">刷新</el-button>
        </template>
        <template v-else-if="viewMode === 'schemaDiff'">
          <template v-if="schemaDiff">
            <span class="text-[var(--el-text-color-secondary)]">库：<strong class="text-[var(--el-text-color-primary)]">{{ schemaDiff.database }}</strong></span>
            <AdminStatusDot
              :type="schemaDiff.total ? 'warning' : 'success'"
              :label="schemaDiff.total ? `差异语句 ${schemaDiff.total} 条` : '无结构漂移'"
            />
            <AdminStatusDot v-if="schemaDiff.dangerousCount" type="danger" :label="`含危险语句 ${schemaDiff.dangerousCount} 条`" />
            <el-button v-if="schemaDiff.total" icon="CopyDocument" @click="copySchemaDiff">复制全部语句</el-button>
          </template>
          <el-button icon="Refresh" :loading="loading" @click="refresh">刷新</el-button>
        </template>
      </template>

      <el-input v-model="searchText" placeholder="搜索表名/注释" clearable prefix-icon="Search" class="!field-w-56" />
    </AdminFilterBar>

    <!-- Go 内存视图 -->
    <GoMemoryPanel v-if="viewMode === 'go_memory' && hasRole('admin')" />

    <!-- 数据库视图 -->
    <template v-if="viewMode === 'tables'">
      <div class="md:flex-1 md:min-h-0">
        <VirtualTable
          ref="tableRef"
          v-loading="tableLoading"
          :data="filteredTables"
          border
          highlight-current-row
          class="cursor-pointer"
          :height="isMobile ? '80dvh' : '100%'"
          row-key="tableName"
          :default-sort="{ prop: 'tableName', order: 'ascending' }"
          @row-click="openDetail"
        >
          <VirtualTableColumn label="表名" prop="tableName" min-width="260" sortable>
            <template #default="{ row }"><CopyText :value="row.tableName" class="font-mono" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="引擎" prop="engine" width="88" sortable show-overflow-tooltip />
          <VirtualTableColumn label="行数" prop="tableRows" width="98" align="right" sortable :sort-method="(a, b) => cmpBig(a.tableRows, b.tableRows)">
            <template #default="{ row }"><span class="tabular-nums">{{ formatNum(row.tableRows) }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn
            :label="sizeSortField === 'indexLength' ? '索引大小' : '数据 / 索引'"
            :prop="sizeSortField"
            min-width="148"
            align="right"
            sortable
            :sort-method="(a, b) => cmpBig(a[sizeSortField], b[sizeSortField])"
          >
            <template #header>
              <span class="inline-flex items-center gap-1">
                <span>{{ sizeSortField === 'indexLength' ? '索引 / 数据' : '数据 / 索引' }}</span>
                <el-dropdown trigger="click" :persistent="false" @command="switchSizeSort">
                  <button type="button" class="p-0 border-0 bg-transparent text-[var(--el-text-color-secondary)] hover:text-[var(--el-color-primary)] cursor-pointer inline-flex items-center" title="切换排序口径" @click.stop>
                    <el-icon><ArrowDown /></el-icon>
                  </button>
                  <template #dropdown>
                    <el-dropdown-menu>
                      <el-dropdown-item command="dataLength">按数据大小排序</el-dropdown-item>
                      <el-dropdown-item command="indexLength">按索引大小排序</el-dropdown-item>
                    </el-dropdown-menu>
                  </template>
                </el-dropdown>
              </span>
            </template>
            <template #default="{ row }">
              <div class="flex flex-col items-end gap-0.5 tabular-nums">
                <span>{{ formatSize(row.dataLength) }}</span>
                <span class="text-[var(--el-text-color-secondary)]">索引 {{ formatSize(row.indexLength) }}</span>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="自增值" prop="autoIncrement" width="102" align="right" sortable :sort-method="(a, b) => cmpBig(a.autoIncrement, b.autoIncrement)" show-overflow-tooltip />
          <VirtualTableColumn label="注释" prop="tableComment" min-width="200" show-overflow-tooltip />
          <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
          <VirtualTableColumn label="操作" width="145" :fixed="isMobile ? false : 'right'" align="left" class-name="small-padding fixed-width table-action-cell">
            <template #default="{ row }">
              <div class="table-action-row" @click.stop="onActionClick($event, row)">
                <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="detail">详情</button>
                <button type="button" :class="btn({ plain: true })" data-act="trend">趋势</button>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>

      <!-- 趋势弹窗 -->
      <el-dialog
        v-model="trendVisible"
        :title="`${trendTableName} 大小趋势`"
        width="min(760px, calc(100vw - 24px))"
        align-center
        append-to-body
        destroy-on-close
        @closed="disposeTrendChart"
      >
        <div class="flex gap-2 mb-3">
          <el-radio-group v-model="trendDays" @change="loadTrend">
            <el-radio-button :value="1">24h</el-radio-button>
            <el-radio-button :value="7">7天</el-radio-button>
            <el-radio-button :value="30">30天</el-radio-button>
          </el-radio-group>
        </div>
        <div v-if="trendNoData" class="text-center text-[var(--el-text-color-secondary)] py-12">暂无趋势数据，等待下次采集</div>
        <div v-else ref="trendChartRef" class="h-80 w-full" />
        <template #footer>
          <el-button @click="trendVisible = false">关闭</el-button>
        </template>
      </el-dialog>

      <!-- 详情抽屉 -->
      <AdminDetailDrawer
        v-model="drawerVisible"
        :title="currentTable || '表详情'"
        :subtitle="currentTableSubtitle"
        size="960px"
        :items="filteredTables"
        :current-item="currentTableRow"
        row-key="tableName"
        @navigate="openDetail"
      >
        <el-tabs v-model="activeTab" class="flex flex-col min-h-0 flex-1" @tab-change="onTabChange">
          <el-tab-pane label="列信息" name="columns">
            <div class="mb-2 flex items-center justify-end">
              <el-button icon="CopyDocument" :disabled="!dbColumns.length" @click="copyColumns">复制列信息</el-button>
            </div>
            <VirtualTable v-loading="columnsLoading" :data="dbColumns" max-height="min(460px, 56dvh)">
              <VirtualTableColumn label="列名" prop="columnName" min-width="150">
                <template #default="{ row }"><CopyText :value="row.columnName" class="font-mono" nowrap /></template>
              </VirtualTableColumn>
              <VirtualTableColumn label="类型" prop="columnType" min-width="140" show-overflow-tooltip />
              <VirtualTableColumn label="可空" prop="isNullable" width="72" show-overflow-tooltip />
              <VirtualTableColumn label="默认值" prop="columnDefault" min-width="100" show-overflow-tooltip />
              <VirtualTableColumn label="Key" prop="columnKey" width="72" show-overflow-tooltip />
              <VirtualTableColumn label="Extra" prop="extra" min-width="130" show-overflow-tooltip />
              <VirtualTableColumn label="注释" prop="columnComment" min-width="150" show-overflow-tooltip />
            </VirtualTable>
          </el-tab-pane>

          <el-tab-pane label="索引" name="indexes">
            <div class="mb-2 flex items-center justify-end">
              <el-button icon="CopyDocument" :disabled="!indexes.length" @click="copyIndexes">复制索引信息</el-button>
            </div>
            <VirtualTable v-loading="indexesLoading" :data="indexes" max-height="min(460px, 56dvh)">
              <VirtualTableColumn label="索引名" prop="Key_name" min-width="170">
                <template #default="{ row }"><CopyText :value="row.Key_name" class="font-mono" nowrap /></template>
              </VirtualTableColumn>
              <VirtualTableColumn label="列名" prop="Column_name" min-width="160">
                <template #default="{ row }"><CopyText :value="row.Column_name" class="font-mono" nowrap /></template>
              </VirtualTableColumn>
              <VirtualTableColumn label="唯一" width="76">
                <template #default="{ row }">{{ row.Non_unique === 0 ? 'YES' : 'NO' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="类型" prop="Index_type" width="100" show-overflow-tooltip />
              <VirtualTableColumn label="序号" prop="Seq_in_index" width="72" show-overflow-tooltip />
              <VirtualTableColumn label="基数" prop="Cardinality" width="100" show-overflow-tooltip />
            </VirtualTable>
          </el-tab-pane>

          <el-tab-pane label="数据" name="data">
            <AdminFilterBar class="mb-2" @submit="handleDataQuery">
              <el-select
                v-model="dataQuery.filterColumn"
                placeholder="选择列"
                clearable
                filterable
                class="!field-w-40"
                @change="onFilterColumnChange"
              >
                <el-option v-for="col in tableData.columns" :key="col" :label="col" :value="col" />
              </el-select>
              <el-input
                v-model="dataQuery.filterValue"
                placeholder="模糊匹配"
                clearable
                class="!field-w-44"
                :disabled="!dataQuery.filterColumn"
                @keyup.enter="handleDataQuery"
              />
              <el-input v-model="quickId" placeholder="ID 跳转" clearable class="!field-w-32" @keyup.enter="handleQuickId" />
              <template #actions>
                <el-button type="primary" icon="Search" native-type="submit" :disabled="!dataQuery.filterColumn">搜索</el-button>
                <el-button icon="Refresh" @click="handleDataReset">重置</el-button>
                <span v-if="tableData.total" class="text-[var(--el-text-color-secondary)] tabular-nums">共 {{ tableData.total }} 行</span>
                <el-button icon="CopyDocument" :disabled="!tableData.rows.length" @click="copyData">复制</el-button>
                <el-dropdown @command="handleExport">
                  <el-button :disabled="!tableData.rows.length">导出 <el-icon class="el-icon--right"><ArrowDown /></el-icon></el-button>
                  <template #dropdown>
                    <el-dropdown-menu>
                      <el-dropdown-item command="json">JSON</el-dropdown-item>
                      <el-dropdown-item command="csv">CSV</el-dropdown-item>
                    </el-dropdown-menu>
                  </template>
                </el-dropdown>
              </template>
            </AdminFilterBar>

            <pagination
              v-show="tableData.total > 0"
              v-model:page="dataQuery.pageNum"
              v-model:limit="dataQuery.pageSize"
              :total="tableData.total"
              :auto-scroll="false"
              storage-key="monitor:database"
              @pagination="loadData"
            />
            <VirtualTable
              ref="dataTableRef"
              v-loading="dataLoading"
              :data="tableData.rows"
              max-height="min(500px, 52dvh)"
              highlight-current-row
              class="cursor-pointer"
              @sort-change="handleDataSortChange"
              @row-click="openRowDetail"
            >
              <VirtualTableColumn
                type="index"
                label="#"
                width="60"
                align="center"
                :index="i => (dataQuery.pageNum - 1) * dataQuery.pageSize + i + 1"
              />
              <VirtualTableColumn
                v-for="col in tableData.columns"
                :key="col"
                :label="col"
                :prop="col"
                min-width="150"
                sortable="custom"
                :sort-orders="['descending', 'ascending', null]"
              >
                <template #default="{ row }">
                  <span v-if="row[col] === null" class="text-[var(--el-text-color-placeholder)] italic">NULL</span>
                  <span
                    v-else-if="isJsonOrLong(row[col])"
                    class="text-[var(--el-color-primary)] cursor-pointer hover:underline"
                    @click.stop="previewCell(col, row[col])"
                  >{{ truncateText(row[col]) }}</span>
                  <span v-else>{{ row[col] }}</span>
                </template>
              </VirtualTableColumn>
            </VirtualTable>
          </el-tab-pane>

          <el-tab-pane label="建表语句" name="createSql">
            <AdminCodeViewer title="建表语句" :value="createSql" placeholder="暂无建表语句" max-height="560px" />
          </el-tab-pane>
        </el-tabs>

        <template #footer-left>
          <el-button icon="CopyDocument" :loading="fullInfoLoading" @click="copyFullInfo">复制完整信息 (给 AI)</el-button>
        </template>
        <template #footer>
          <el-button @click="drawerVisible = false">关闭</el-button>
        </template>
      </AdminDetailDrawer>

      <!-- 单元格预览 -->
      <el-dialog
        v-model="cellPreviewVisible"
        :title="cellPreviewTitle"
        width="min(760px, calc(100vw - 24px))"
        align-center
        append-to-body
        destroy-on-close
      >
        <AdminCodeViewer :title="cellPreviewTitle" :value="cellPreviewContent" default-tree max-height="60dvh" />
        <template #footer>
          <el-button @click="cellPreviewVisible = false">关闭</el-button>
        </template>
      </el-dialog>

      <!-- 行详情 -->
      <el-dialog
        v-model="rowDetailVisible"
        title="行详情"
        class="admin-dialog-table"
        width="min(1360px, calc(100vw - 48px))"
        align-center
        append-to-body
        destroy-on-close
      >
        <VirtualTable :data="rowDetailData" height="100%">
          <VirtualTableColumn label="列名" prop="column" width="240">
            <template #default="{ row }"><CopyText :value="row.column" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="值" min-width="400">
            <template #default="{ row }">
              <span v-if="row.value === null" class="text-[var(--el-text-color-placeholder)] italic">NULL</span>
              <span
                v-else-if="isJsonOrLong(row.value)"
                class="text-[var(--el-color-primary)] cursor-pointer hover:underline"
                @click="previewCell(row.column, row.value)"
              >{{ truncateText(row.value) }}</span>
              <CopyText v-else :value="row.value" />
            </template>
          </VirtualTableColumn>
        </VirtualTable>
        <template #footer>
          <el-button @click="rowDetailVisible = false">关闭</el-button>
        </template>
      </el-dialog>
    </template>

    <!-- Redis 内存视图 -->
    <template v-if="viewMode === 'redis'">
      <div v-if="redisSnapshot" class="grid grid-cols-2 md:grid-cols-4 gap-3">
        <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3.5 py-2.5">
          <div class="text-[var(--el-text-color-secondary)]">总 Key 数</div>
          <div class="text-lg font-semibold mt-1 tabular-nums">
            <CopyText :value="formatNum(redisSnapshot.totalKeys)" :copy-value="redisSnapshot.totalKeys" class="font-mono" />
          </div>
        </div>
        <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3.5 py-2.5">
          <div class="text-[var(--el-text-color-secondary)]">已用内存</div>
          <div class="text-lg font-semibold mt-1 tabular-nums">
            <CopyText :value="redisSnapshot.usedMemoryHuman" class="font-mono" />
          </div>
        </div>
        <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3.5 py-2.5">
          <div class="text-[var(--el-text-color-secondary)]">采样 Key 数</div>
          <div class="text-lg font-semibold mt-1 tabular-nums">
            <CopyText :value="formatNum(redisSnapshot.sampledKeys)" :copy-value="redisSnapshot.sampledKeys" class="font-mono" />
          </div>
        </div>
        <div class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3.5 py-2.5">
          <div class="text-[var(--el-text-color-secondary)]">快照时间</div>
          <div class="mt-1 tabular-nums">
            <CopyText :value="redisSnapshot.snapshotAt ? formatTime(redisSnapshot.snapshotAt) : ''" class="font-mono" nowrap />
          </div>
        </div>
      </div>
      <div v-else-if="!redisLoading" class="text-center text-[var(--el-text-color-secondary)] py-8">暂无数据，等待首次采集</div>

      <div v-if="redisHistory.length > 1" class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-3">
        <div ref="redisChartRef" class="h-52 w-full" />
      </div>

      <template v-if="redisSnapshot?.topKeys?.length">
        <h4 class="m-0 font-semibold">Top {{ redisSnapshot.topKeys.length }} 大 Key</h4>
        <VirtualTable :data="redisSnapshot.topKeys" border :max-height="300">
          <VirtualTableColumn prop="key" label="Key" min-width="300">
            <template #default="{ row }"><CopyText :value="row.key" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="大小" width="120" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ formatBytes(row.bytes) }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn prop="type" label="类型" width="100" align="center" show-overflow-tooltip />
          <VirtualTableColumn label="TTL" width="110" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.ttl === -1 ? '无' : row.ttl === -2 ? '已过期' : row.ttl + 's' }}</span></template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>

      <template v-if="redisSnapshot?.prefixStats?.length">
        <h4 class="m-0 mt-1 font-semibold">前缀分布 (采样)</h4>
        <VirtualTable :data="redisSnapshot.prefixStats" border :max-height="300">
          <VirtualTableColumn prop="prefix" label="前缀" min-width="260">
            <template #default="{ row }"><CopyText :value="row.prefix" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="count" prop="count" label="Key 数量" width="130" align="right" show-overflow-tooltip />
          <VirtualTableColumn label="占用" width="130" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ formatBytes(row.totalBytes) }}</span></template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>
    </template>

    <!-- 结构漂移（只读对比） -->
    <template v-if="viewMode === 'schemaDiff'">
      <div v-if="schemaDiff && !schemaDiff.total" class="py-6 text-center text-sm text-[var(--el-text-color-secondary)] select-none">无结构漂移：init.sql 与库一致</div>

      <div v-else-if="schemaDiff" class="md:flex-1 md:min-h-0">
        <VirtualTable
          ref="schemaDiffTableRef"
          v-loading="loading"
          :data="schemaDiff.statements"
          border
          :height="isMobile ? '80dvh' : '100%'"
          row-key="index"
        >
          <VirtualTableColumn prop="index" label="#" width="64" align="center" />
          <VirtualTableColumn label="类型" width="120" align="center">
            <template #default="{ row }">
              <AdminStatusDot
                :type="SCHEMA_DIFF_TAG[row.category] ?? 'info'"
                :label="SCHEMA_DIFF_LABEL[row.category] ?? row.category"
              />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn prop="sql" label="语句" min-width="460">
            <template #default="{ row }"><CopyText :value="row.sql" class="font-mono" /></template>
          </VirtualTableColumn>
          <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
          <VirtualTableColumn label="操作" width="88" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'">
            <template #default="{ row }">
              <div class="table-action-row" @click.stop="onSchemaDiffActionClick($event, row)">
                <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="sqlDetail">详情</button>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>

      <AdminDetailDrawer
        :model-value="Boolean(selectedSchemaDiff)"
        title="差异语句详情"
        :subtitle="selectedSchemaDiff ? `#${selectedSchemaDiff.index} · ${SCHEMA_DIFF_LABEL[selectedSchemaDiff.category] ?? selectedSchemaDiff.category}` : ''"
        size="780px"
        :items="schemaDiff?.statements ?? []"
        :current-item="selectedSchemaDiff"
        row-key="index"
        @update:model-value="open => { if (!open) selectedSchemaDiff = null }"
        @navigate="row => { selectedSchemaDiff = row }"
      >
        <template v-if="selectedSchemaDiff" #badge>
          <AdminStatusDot
            :type="SCHEMA_DIFF_TAG[selectedSchemaDiff.category] ?? 'info'"
            :label="SCHEMA_DIFF_LABEL[selectedSchemaDiff.category] ?? selectedSchemaDiff.category"
          />
        </template>
        <AdminCodeViewer v-if="selectedSchemaDiff" title="建议调整 SQL（只读）" :value="selectedSchemaDiff.sql" max-height="60dvh" />
      </AdminDetailDrawer>
    </template>
  </div>
</template>

<script setup>
import { computed, nextTick, onMounted, onUnmounted, reactive, ref, watch } from 'vue'
import { ArrowDown } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as httpApis from '@/admin/libs/http_api.js'
import { copyToClipboard as copyToClipboardShared } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasRole } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { chartDarkMode, echarts, getChartColors } from '@/shared/libs/echarts.js'
import { formatDateTime, formatUtc } from '@/shared/libs/lib.js'
import { cmpBig, formatThousands as formatNum, sumBig } from '@/shared/libs/number_format.js'
import GoMemoryPanel from './go_memory_panel.vue'

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const tableRef = ref(null)
const schemaDiffTableRef = ref(null)
const sizeSortField = ref('dataLength')
const switchSizeSort = (field) => {
  sizeSortField.value = field
  nextTick(() => tableRef.value?.sort?.(field, 'descending'))
}

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位随 appStore.size 同步。
const { btn } = useTablePopper(computed(() => appStore.size))

const viewQuickOptions = computed(() => [
  { value: 'tables', label: '数据库' },
  { value: 'redis', label: 'Redis 内存' },
  ...(hasRole('admin') ? [{ value: 'go_memory', label: 'Go 内存' }] : []),
  { value: 'schemaDiff', label: '结构漂移' },
])

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'detail') openDetail(row)
  else if (actEl.dataset.act === 'trend') showTrend(row.tableName)
}

const onSchemaDiffActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'sqlDetail') selectedSchemaDiff.value = row
}

const viewMode = ref('tables')
const loading = ref(false)
const copyToClipboard = (text) => copyToClipboardShared(text, { silent: true })

// ========== 数据库: 表列表 ==========
const tables = ref([])
const tableLoading = ref(false)
const searchText = ref('')

const filteredTables = computed(() => {
  if (!searchText.value) return tables.value
  const keyword = searchText.value.toLowerCase()
  return tables.value.filter((table) => table.tableName.toLowerCase().includes(keyword) || (table.tableComment && table.tableComment.toLowerCase().includes(keyword)))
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
  nextTick(() => {
    if (!trendChartRef.value) return
    trendChart?.dispose()
    trendChart = echarts.init(trendChartRef.value)
    const xData = data.map((point) => formatUtc(point.snapshotAt, 'MM-dd HH:mm'))
    const { textColor, gridColor } = getChartColors()
    trendChart.setOption({
      tooltip: { trigger: 'axis' },
      legend: { data: ['数据', '索引', '行数'], top: 0, textStyle: { color: textColor } },
      grid: { top: 36, right: 60, bottom: 24, left: 60 },
      xAxis: { type: 'category', data: xData, axisLabel: { color: textColor } },
      yAxis: [
        { type: 'value', name: 'MB', axisLabel: { color: textColor }, splitLine: { lineStyle: { color: gridColor } } },
        { type: 'value', name: '行数', axisLabel: { color: textColor }, splitLine: { show: false } },
      ],
      series: [
        { name: '数据', type: 'line', data: data.map((point) => Number(point.dataSizeMb)), itemStyle: { color: '#3b82f6' }, smooth: true },
        { name: '索引', type: 'line', data: data.map((point) => Number(point.indexSizeMb)), itemStyle: { color: '#f59e0b' }, smooth: true },
        { name: '行数', type: 'line', yAxisIndex: 1, data: data.map((point) => Number(point.tableRows)), itemStyle: { color: '#10b981' }, smooth: true },
      ],
    })
  })
}

const disposeTrendChart = () => { trendChart?.dispose(); trendChart = null }

// ========== 数据库: 详情抽屉 ==========
const drawerVisible = ref(false)
const currentTable = ref('')
const currentTableRow = computed(() => filteredTables.value.find((table) => table.tableName === currentTable.value) ?? null)
const currentTableSubtitle = computed(() => {
  const row = currentTableRow.value
  if (!row) return ''
  return [row.engine, `${formatNum(row.tableRows)} 行`, formatSize(row.dataLength), row.tableComment].filter(Boolean).join(' · ')
})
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
  void loadColumns()
}

const onTabChange = (tab) => {
  if (tab === 'columns' && !dbColumns.value.length) void loadColumns()
  if (tab === 'indexes' && !indexes.value.length) void loadIndexes()
  if (tab === 'data' && !dataLoaded) void loadData()
  if (tab === 'createSql' && !createSql.value) void loadCreateSql()
}

const loadColumns = async () => {
  columnsLoading.value = true
  const version = detailVersion
  const res = await httpApis.getDbColumnsApi(currentTable.value)
  columnsLoading.value = false
  if (version !== detailVersion) return
  if (res) dbColumns.value = res.data ?? []
}

const loadIndexes = async () => {
  indexesLoading.value = true
  const version = detailVersion
  const res = await httpApis.getDbIndexesApi(currentTable.value)
  indexesLoading.value = false
  if (version !== detailVersion) return
  if (res) indexes.value = res.data ?? []
}

const loadData = async () => {
  dataLoading.value = true
  const version = detailVersion
  const params = { ...dataQuery }
  if (!params.filterColumn) { delete params.filterColumn; delete params.filterValue; delete params.filterMode }
  if (!params.filterMode) delete params.filterMode
  if (!params.orderByColumn) { delete params.orderByColumn; delete params.isAsc }
  const res = await httpApis.getDbDataApi(currentTable.value, params)
  dataLoading.value = false
  if (version !== detailVersion) return
  if (res?.data) {
    tableData.value = { columns: res.data.columns ?? [], rows: res.data.rows ?? [], total: res.data.total ?? 0 }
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
  void loadData()
}

const handleDataReset = () => {
  resetDataQuery()
  dataTableRef.value?.clearSort()
  void loadData()
}

const onFilterColumnChange = () => { dataQuery.filterValue = '' }

const handleQuickId = () => {
  if (!quickId.value) return
  const pkCols = dbColumns.value.filter((col) => col.columnKey === 'PRI')
  if (pkCols.length === 0) { ElMessage.warning('该表没有主键列，无法使用 ID 跳转'); return }
  if (pkCols.length > 1) { ElMessage.warning('该表是复合主键，不支持 ID 跳转'); return }
  dataQuery.filterColumn = pkCols[0].columnName
  dataQuery.filterValue = quickId.value
  dataQuery.filterMode = 'exact'
  dataQuery.pageNum = 1
  void loadData()
}

const loadCreateSql = async () => {
  const version = detailVersion
  const res = await httpApis.getDbCreateSqlApi(currentTable.value)
  if (version !== detailVersion) return
  if (res?.data) createSql.value = res.data.createSql ?? ''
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
  try { const parsed = JSON.parse(content); content = JSON.stringify(parsed, null, 2) } catch { /* 保留非 JSON 原始内容 */ }
  cellPreviewContent.value = content
  cellPreviewVisible.value = true
}

const rowDetailVisible = ref(false)
const rowDetailData = ref([])

const openRowDetail = (row) => {
  rowDetailData.value = tableData.value.columns.map((col) => ({ column: col, value: row[col] }))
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
    for (const row of rows) lines.push(cols.map((col) => escape(row[col])).join(','))
    content = '\uFEFF' + lines.join('\n')
    filename = `${currentTable.value}.csv`
    type = 'text/csv'
  }
  const blob = new Blob([content], { type })
  const url = URL.createObjectURL(blob)
  const link = document.createElement('a')
  link.href = url
  link.download = filename
  link.click()
  URL.revokeObjectURL(url)
}

// ========== 数据库: 复制 ==========
const toTextTable = (headers, rows) => {
  const lines = [headers.join(' | '), headers.map((h) => '-'.repeat(h.length)).join(' | ')]
  for (const row of rows) lines.push(headers.map((h) => String(row[h] ?? '')).join(' | '))
  return lines.join('\n')
}

const copyAllTables = () => {
  const displayHeaders = ['表名', '引擎', '行数', '数据量', '索引量', '自增值', '注释']
  const rows = tables.value.map((table) => ({
    表名: table.tableName, 引擎: table.engine, 行数: table.tableRows,
    数据量: formatSize(table.dataLength), 索引量: formatSize(table.indexLength),
    自增值: table.autoIncrement, 注释: table.tableComment,
  }))
  copyToClipboard(toTextTable(displayHeaders, rows))
}

const copyColumns = () => {
  const displayHeaders = ['列名', '类型', '可空', '默认值', 'Key', 'Extra', '注释']
  const rows = dbColumns.value.map((col) => ({
    列名: col.columnName, 类型: col.columnType, 可空: col.isNullable,
    默认值: col.columnDefault, Key: col.columnKey, Extra: col.extra, 注释: col.columnComment,
  }))
  copyToClipboard(`Table: ${currentTable.value}\n${toTextTable(displayHeaders, rows)}`)
}

const copyIndexes = () => {
  const displayHeaders = ['索引名', '列名', '唯一', '类型', '序号', '基数']
  const rows = indexes.value.map((idx) => ({
    索引名: idx.Key_name, 列名: idx.Column_name, 唯一: idx.Non_unique === 0 ? 'YES' : 'NO',
    类型: idx.Index_type, 序号: idx.Seq_in_index, 基数: idx.Cardinality,
  }))
  copyToClipboard(`Table: ${currentTable.value} (Indexes)\n${toTextTable(displayHeaders, rows)}`)
}

const copyData = () => {
  const cols = tableData.value.columns
  const rows = tableData.value.rows
  const lines = [cols.join(' | '), cols.map((col) => '-'.repeat(col.length)).join(' | ')]
  for (const row of rows) lines.push(cols.map((col) => String(row[col] ?? '')).join(' | '))
  copyToClipboard(`Table: ${currentTable.value} (第 ${dataQuery.pageNum} 页, ${rows.length} 行 / ${tableData.value.total} 总行)\n${lines.join('\n')}`)
}

const fullInfoLoading = ref(false)
const copyFullInfo = async () => {
  fullInfoLoading.value = true
  const version = detailVersion
  const name = currentTable.value
  const results = await Promise.all([
    httpApis.getDbColumnsApi(name),
    httpApis.getDbIndexesApi(name),
    httpApis.getDbCreateSqlApi(name),
  ])
  if (version !== detailVersion) return
  fullInfoLoading.value = false
  const [colRes, idxRes, sqlRes] = results
  if (!colRes || !idxRes || !sqlRes) return
  const colHeaders = ['列名', '类型', '可空', '默认值', 'Key', 'Extra', '注释']
  const colRows = colRes.data.map((col) => ({ 列名: col.columnName, 类型: col.columnType, 可空: col.isNullable, 默认值: col.columnDefault, Key: col.columnKey, Extra: col.extra, 注释: col.columnComment }))
  const idxHeaders = ['索引名', '列名', '唯一', '类型']
  const idxRows = idxRes.data.map((idx) => ({ 索引名: idx.Key_name, 列名: idx.Column_name, 唯一: idx.Non_unique === 0 ? 'YES' : 'NO', 类型: idx.Index_type }))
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
const selectedSchemaDiff = ref(null)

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
  const xData = sorted.map((point) => formatUtc(point.snapshotAt, 'MM-dd HH:mm'))
  const { textColor, gridColor } = getChartColors()
  redisChart.setOption({
    tooltip: { trigger: 'axis' },
    legend: { data: ['内存 (MB)', 'Key 数'], top: 0, textStyle: { color: textColor } },
    grid: { top: 36, right: 60, bottom: 24, left: 60 },
    xAxis: { type: 'category', data: xData, axisLabel: { color: textColor } },
    yAxis: [
      { type: 'value', name: 'MB', axisLabel: { color: textColor }, splitLine: { lineStyle: { color: gridColor } } },
      { type: 'value', name: 'Key 数', axisLabel: { color: textColor }, splitLine: { show: false } },
    ],
    series: [
      { name: '内存 (MB)', type: 'line', data: sorted.map((point) => (point.usedMemory / 1024 / 1024).toFixed(1)), itemStyle: { color: '#ef4444' }, smooth: true, areaStyle: { opacity: 0.1 } },
      { name: 'Key 数', type: 'line', yAxisIndex: 1, data: sorted.map((point) => point.totalKeys), itemStyle: { color: '#3b82f6' }, smooth: true },
    ],
  })
}

// ========== 通用 ==========
const formatTime = (t) => formatDateTime(t)
const formatSize = (bytes) => {
  const value = Number(bytes)
  if (!value || !isFinite(value)) return '0'
  if (value < 1024) return value + ' B'
  if (value < 1024 * 1024) return (value / 1024).toFixed(1) + ' KB'
  return (value / 1024 / 1024).toFixed(1) + ' MB'
}
const formatBytes = (bytes) => {
  if (bytes < 1024) return bytes + ' B'
  if (bytes < 1048576) return (bytes / 1024).toFixed(1) + ' KB'
  return (bytes / 1048576).toFixed(1) + ' MB'
}

const refresh = () => {
  if (viewMode.value === 'go_memory') return
  if (viewMode.value === 'tables') void loadTables()
  else if (viewMode.value === 'schemaDiff') void loadSchemaDiff()
  else void loadRedisMemory()
}

watch(viewMode, (mode) => {
  if (mode === 'tables') {
    if (!tables.value.length) void loadTables()
    if (redisChart) { redisChart.dispose(); redisChart = null }
  }
  if (mode === 'redis') {
    if (!redisSnapshot.value) void loadRedisMemory()
    else nextTick(renderRedisChart)
  }
  if (mode === 'schemaDiff' && !schemaDiff.value) void loadSchemaDiff()
})

watch(chartDarkMode, () => {
  if (trendChart && trendVisible.value) { disposeTrendChart(); void loadTrend() }
  if (redisChart && viewMode.value === 'redis') { redisChart.dispose(); redisChart = null; renderRedisChart() }
})

const handleResize = () => { redisChart?.resize(); trendChart?.resize() }
onMounted(() => { void loadTables(); window.addEventListener('resize', handleResize) })
onUnmounted(() => { window.removeEventListener('resize', handleResize); trendChart?.dispose(); redisChart?.dispose() })
</script>
