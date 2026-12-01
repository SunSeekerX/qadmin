<template>
  <div class="app-container flex flex-col gap-2.5 min-h-0" :class="viewMode === 'tables' && !isMobile ? 'md:h-full' : ''">
    <TimeColumnProbe v-model="timeColumnWidth" />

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
            共 {{ tables.length }} 张表 · 磁盘总量 {{ formatSize(sumBig(tables, row => row.diskBytes)) }}
          </span>
          <el-button icon="CopyDocument" :disabled="!tables.length" @click="copyAllTables">复制全部表信息</el-button>
          <el-button icon="Refresh" :loading="tableLoading" @click="refresh">刷新</el-button>
        </template>
        <template v-else>
          <span v-if="ddlDatabase" class="text-[var(--el-text-color-secondary)]">当前库：{{ ddlDatabase }}</span>
          <el-button type="primary" :loading="diffLoading" @click="loadSchemaDiff">Schema 检查</el-button>
          <el-button :loading="snapshotLoading" @click="loadSchemaSnapshot">Schema 快照</el-button>
          <el-popconfirm
            v-if="hasPermiOr(['monitor:clickhouse:ddl'])"
            :title="`将在 ${ddlDatabase || 'ClickHouse'} 库执行 clickhouse_ddl.sql 中属于当前库的 DDL 语句（幂等操作）`"
            width="340"
            confirm-button-text="执行"
            @confirm="handleExecuteDdl"
          >
            <template #reference>
              <el-button type="warning" :loading="ddlExecuting">执行 DDL</el-button>
            </template>
          </el-popconfirm>
          <el-button icon="Refresh" :loading="loading" @click="refresh">刷新</el-button>
        </template>
      </template>

      <el-input v-model="searchText" placeholder="搜索表名" clearable prefix-icon="Search" class="!field-w-56" />
    </AdminFilterBar>

    <!-- 表概览 -->
    <template v-if="viewMode === 'tables'">
      <el-alert
        v-if="tableError || tableStatsWarning"
        :title="tableError || tableStatsWarning"
        :type="tableError ? 'error' : 'warning'"
        :closable="false"
        show-icon
        class="shrink-0"
      />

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
          <VirtualTableColumn label="表名" prop="tableName" min-width="190" sortable>
            <template #default="{ row }"><CopyText :value="row.tableName" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="引擎" prop="engine" min-width="130" sortable show-overflow-tooltip />
          <VirtualTableColumn label="行数" prop="activeRows" width="105" align="right" sortable :sort-method="(a, b) => cmpBig(a.activeRows, b.activeRows)">
            <template #default="{ row }"><span class="tabular-nums">{{ row.activeRows == null ? '未提供' : formatNum(row.activeRows) }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="磁盘大小" prop="diskBytes" width="110" align="right" sortable :sort-method="(a, b) => cmpBig(a.diskBytes, b.diskBytes)">
            <template #default="{ row }"><span class="tabular-nums">{{ row.diskBytes == null ? '未提供' : formatSize(row.diskBytes) }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="分区数" prop="partitionCount" width="95" align="right" sortable :sort-method="(a, b) => cmpBig(a.partitionCount ?? -1, b.partitionCount ?? -1)">
            <template #default="{ row }"><span class="tabular-nums">{{ row.partitionCount == null ? '不可用' : formatNum(row.partitionCount) }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="排序键" prop="sortingKey" min-width="150">
            <template #default="{ row }"><CopyText :value="row.sortingKey" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="修改时间" prop="metadataModificationTime" :width="timeColumnWidth" sortable>
            <template #default="{ row }">
              <CopyText :value="row.metadataModificationTime ? formatDateTime(row.metadataModificationTime) : ''" class="font-mono tabular-nums" nowrap />
            </template>
          </VirtualTableColumn>
          <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
          <VirtualTableColumn label="操作" width="88" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'">
            <template #default="{ row }">
              <div class="table-action-row" @click.stop="onTableActionClick($event, row)">
                <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="detail">详情</button>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>

      <!-- 表详情抽屉 -->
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
              <el-button icon="CopyDocument" :disabled="!chColumns.length" @click="copyColumns">复制列信息</el-button>
            </div>
            <VirtualTable v-loading="columnsLoading" :data="chColumns" max-height="min(460px, 56dvh)">
              <VirtualTableColumn label="列名" prop="columnName" min-width="160">
                <template #default="{ row }"><CopyText :value="row.columnName" class="font-mono" nowrap /></template>
              </VirtualTableColumn>
              <VirtualTableColumn label="类型" prop="columnType" min-width="170" show-overflow-tooltip />
              <VirtualTableColumn label="默认类型" prop="defaultKind" width="100" show-overflow-tooltip />
              <VirtualTableColumn label="默认表达式" prop="defaultExpression" min-width="140" show-overflow-tooltip />
              <VirtualTableColumn label="排序键" width="76" align="center">
                <template #default="{ row }">{{ row.isInSortingKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="主键" width="68" align="center">
                <template #default="{ row }">{{ row.isInPrimaryKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
              <VirtualTableColumn label="分区键" width="76" align="center">
                <template #default="{ row }">{{ row.isInPartitionKey ? 'Y' : '' }}</template>
              </VirtualTableColumn>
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
              storage-key="monitor:clickhouse"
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

    <!-- DDL 管理 -->
    <template v-if="viewMode === 'ddl'">
      <el-alert v-if="ddlResult" :type="ddlResult.errors.length ? 'warning' : 'success'" :closable="true" class="shrink-0" @close="ddlResult = null">
        <template #title>
          DDL 执行完成: 共 {{ ddlResult.total }} 条, 执行 {{ ddlResult.executed }} 条, 跳过 {{ ddlResult.skipped }} 条, 错误 {{ ddlResult.errors.length }} 条
        </template>
        <template v-if="ddlResult.warnings?.length || ddlResult.errors.length" #default>
          <div v-for="(warn, i) in (ddlResult.warnings || [])" :key="'w' + i" class="mt-1 text-[var(--el-color-warning)]">{{ warn }}</div>
          <div v-for="(err, i) in ddlResult.errors" :key="'e' + i" class="mt-2">
            <div class="text-[var(--el-color-danger)]">{{ err.error }}</div>
            <pre class="text-[var(--el-text-color-secondary)] mt-1 whitespace-pre-wrap break-words">{{ err.sql }}</pre>
          </div>
        </template>
      </el-alert>

      <!-- Schema Diff 结果 -->
      <template v-if="ddlSubView === 'diff' && schemaDiff">
        <div class="flex flex-wrap items-center justify-between gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-2">
          <div class="flex flex-wrap items-center gap-2">
            <span class="font-semibold">{{ schemaDiff.database }} 库 Schema 检查</span>
            <AdminStatusDot
              v-if="diffSummary.missing === 0 && diffSummary.drift === 0 && mvSummary.missing === 0 && mvSummary.drift === 0 && schemaDiff.unexpectedTables.length === 0 && !schemaDiff.unexpectedMvs?.length"
              type="success"
              label="所有表和物化视图与 DDL 一致"
            />
            <template v-else>
              <AdminStatusDot type="warning" :label="`表: 缺失 ${diffSummary.missing} / 漂移 ${diffSummary.drift} / 一致 ${diffSummary.ok}`" />
              <AdminStatusDot v-if="mvSummary.total" type="warning" :label="`视图: 缺失 ${mvSummary.missing} / 漂移 ${mvSummary.drift} / 一致 ${mvSummary.ok}`" />
              <span v-if="schemaDiff.unexpectedTables.length" class="text-[var(--el-color-warning)]">DDL 外的表: {{ schemaDiff.unexpectedTables.join(', ') }}</span>
              <span v-if="schemaDiff.unexpectedMvs?.length" class="text-[var(--el-color-warning)]">DDL 外的视图: {{ schemaDiff.unexpectedMvs.join(', ') }}</span>
            </template>
          </div>
          <el-button @click="ddlSubView = ''">关闭</el-button>
        </div>

        <VirtualTable ref="diffTableRef" :data="schemaDiff.diffs" border row-key="tableName" :max-height="diffTableMaxHeight">
          <VirtualTableColumn type="expand">
            <template #default="{ row }">
              <div v-if="row.status !== 'ok'" class="p-4 space-y-2">
                <template v-if="row.missingColumns.length">
                  <h4 class="m-0 font-semibold text-[var(--el-color-danger)]">缺失列</h4>
                  <div v-for="col in row.missingColumns" :key="col.name" class="ml-2 font-mono">{{ col.name }} ({{ col.type }})</div>
                </template>
                <template v-if="row.typeChanges.length">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">类型不匹配</h4>
                  <div v-for="col in row.typeChanges" :key="col.name" class="ml-2">
                    {{ col.name }}: 期望 {{ col.expected }}, 实际 {{ col.actual }}
                  </div>
                </template>
                <template v-if="row.defaultChanges?.length">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">默认值不匹配</h4>
                  <div v-for="col in row.defaultChanges" :key="col.name" class="ml-2">
                    {{ col.name }}: 期望 {{ col.expected }}, 实际 {{ col.actual }}
                  </div>
                </template>
                <template v-if="row.engineDiff">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">引擎不匹配</h4>
                  <div class="ml-2">期望 {{ row.engineDiff.expected }}, 实际 {{ row.engineDiff.actual }}</div>
                </template>
                <template v-if="row.sortingKeyDiff">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">排序键不匹配</h4>
                  <div class="ml-2">期望 {{ row.sortingKeyDiff.expected }}, 实际 {{ row.sortingKeyDiff.actual }}</div>
                </template>
                <template v-if="row.partitionKeyDiff">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">分区键不匹配</h4>
                  <div class="ml-2">期望 {{ row.partitionKeyDiff.expected }}, 实际 {{ row.partitionKeyDiff.actual }}</div>
                </template>
                <template v-if="row.ttlDiff">
                  <h4 class="m-0 font-semibold text-[var(--el-color-warning)]">TTL 不匹配</h4>
                  <div class="ml-2">期望 {{ row.ttlDiff.expected }}, 实际 {{ row.ttlDiff.actual }}</div>
                </template>
                <template v-if="row.extraColumns.length">
                  <h4 class="m-0 font-semibold text-[var(--el-text-color-secondary)]">DDL 外的额外列</h4>
                  <div class="ml-2 text-[var(--el-text-color-secondary)]">{{ row.extraColumns.join(', ') }}</div>
                </template>
              </div>
              <div v-else class="p-4 text-[var(--el-text-color-secondary)]">
                结构一致, {{ row.extraColumns.length ? '额外列: ' + row.extraColumns.join(', ') : '无额外列' }}
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="表名" prop="tableName" min-width="220">
            <template #default="{ row }"><CopyText :value="row.tableName" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="状态" width="105" align="center">
            <template #default="{ row }">
              <AdminStatusDot
                :type="row.status === 'ok' ? 'success' : row.status === 'missing' ? 'danger' : 'warning'"
                :label="row.status === 'ok' ? '一致' : row.status === 'missing' ? '缺失' : '漂移'"
              />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="缺失列" width="88" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.missingColumns.length || '' }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="类型变更" width="96" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.typeChanges.length || '' }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="默认值" width="88" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.defaultChanges?.length || '' }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="额外列" width="88" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.extraColumns.length || '' }}</span></template>
          </VirtualTableColumn>
        </VirtualTable>

        <!-- 物化视图 diff -->
        <template v-if="schemaDiff.mvDiffs?.length">
          <h4 class="m-0 mt-2 font-semibold">物化视图</h4>
          <VirtualTable :data="schemaDiff.mvDiffs" border max-height="min(360px, 45dvh)">
            <VirtualTableColumn label="视图名" prop="name" min-width="220">
              <template #default="{ row }"><CopyText :value="row.name" class="font-mono" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn label="状态" width="105" align="center">
              <template #default="{ row }">
                <AdminStatusDot
                  :type="row.status === 'ok' ? 'success' : row.status === 'missing' ? 'danger' : 'warning'"
                  :label="row.status === 'ok' ? '一致' : row.status === 'missing' ? '缺失' : '漂移'"
                />
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="差异详情" min-width="320">
              <template #default="{ row }">
                <div v-if="row.toTableDiff" class="text-[var(--el-color-warning)]">
                  TO 目标表: 期望 {{ row.toTableDiff.expected }}, 实际 {{ row.toTableDiff.actual }}
                </div>
                <div v-if="row.selectDiff" class="text-[var(--el-color-warning)] mt-1">
                  SELECT 内容不一致
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </template>
      </template>

      <!-- Schema 快照 -->
      <template v-if="ddlSubView === 'snapshot' && schemaSnapshot">
        <div class="flex flex-wrap items-center justify-between gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-2">
          <span class="text-[var(--el-text-color-secondary)] tabular-nums">{{ schemaSnapshot.database }} 库 · 共 {{ schemaSnapshot.tables.length }} 张表</span>
          <div class="flex flex-wrap items-center gap-2 [&_.el-button+_.el-button]:!ml-0">
            <el-button icon="CopyDocument" @click="copyAllSchema">复制全部 Schema</el-button>
            <el-button @click="ddlSubView = ''">关闭</el-button>
          </div>
        </div>
        <VirtualTable ref="snapshotTableRef" :data="schemaSnapshot.tables" border row-key="tableName" :max-height="snapshotTableMaxHeight">
          <VirtualTableColumn type="expand">
            <template #default="{ row }">
              <div class="p-4 space-y-3">
                <div class="flex items-center justify-between gap-2">
                  <h4 class="m-0 font-semibold">列信息 ({{ row.columns.length }} 列)</h4>
                  <!-- 纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
                  <div @click="onSnapshotActionClick($event, row)">
                    <button type="button" :class="btn()" data-act="copySchemaTable"><el-icon><CopyDocument /></el-icon><span>复制该表信息</span></button>
                  </div>
                </div>
                <VirtualTable :data="row.columns" border max-height="min(360px, 45dvh)">
                  <VirtualTableColumn label="列名" prop="name" min-width="160">
                    <template #default="{ row: col }"><CopyText :value="col.name" class="font-mono" nowrap /></template>
                  </VirtualTableColumn>
                  <VirtualTableColumn label="类型" prop="type" min-width="180" show-overflow-tooltip />
                  <VirtualTableColumn label="默认类型" prop="defaultKind" width="100" show-overflow-tooltip />
                  <VirtualTableColumn label="默认表达式" prop="defaultExpression" min-width="160" show-overflow-tooltip />
                </VirtualTable>
                <AdminCodeViewer title="建表语句" :value="row.createTableSql" max-height="360px" />
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="表名" prop="tableName" min-width="190">
            <template #default="{ row }"><CopyText :value="row.tableName" class="font-mono" nowrap /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="引擎" prop="engineFull" min-width="170" show-overflow-tooltip />
          <VirtualTableColumn label="分区" prop="partitionKey" min-width="135" show-overflow-tooltip />
          <VirtualTableColumn label="排序键" prop="sortingKey" min-width="160" show-overflow-tooltip />
          <VirtualTableColumn label="TTL" prop="ttlExpression" min-width="150" show-overflow-tooltip />
          <VirtualTableColumn label="列数" width="80" align="right">
            <template #default="{ row }"><span class="tabular-nums">{{ row.columns.length }}</span></template>
          </VirtualTableColumn>
        </VirtualTable>
      </template>

      <!-- DDL 文件内容 -->
      <AdminCodeViewer
        v-if="!ddlSubView && ddlContent"
        title="clickhouse_ddl.sql"
        :value="ddlContent"
        max-height="calc(100dvh - 240px)"
      />
    </template>
  </div>
</template>

<script setup>
import { computed, onMounted, reactive, ref } from 'vue'
import { ArrowDown } from '@element-plus/icons-vue'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import * as httpApis from '@/admin/libs/http_api.js'
import { copyToClipboard as copyToClipboardShared } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import { cmpBig, formatThousands as formatNum, sumBig } from '@/shared/libs/number_format.js'

const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const timeColumnWidth = ref(230)
const viewQuickOptions = [
  { value: 'tables', label: '表概览' },
  { value: 'ddl', label: 'DDL 管理' },
]

// 纯 HTML 按钮的 class + 整格事件委托，尺寸档位随 appStore.size 同步。
const { btn } = useTablePopper(computed(() => appStore.size))

const onTableActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'detail') openDetail(row)
}

const onSnapshotActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  if (actEl.dataset.act === 'copySchemaTable') copySchemaTable(row)
}

const tableRef = ref(null)
const diffTableRef = ref(null)
const diffTableMaxHeight = useTableMaxHeight(diffTableRef)
const snapshotTableRef = ref(null)
const snapshotTableMaxHeight = useTableMaxHeight(snapshotTableRef)

const viewMode = ref('tables')
const loading = ref(false)
const copyToClipboard = (text) => copyToClipboardShared(text, { silent: true })

// ========== 表概览 ==========
const tables = ref([])
const tableLoading = ref(false)
const tableError = ref('')
const tableStatsWarning = computed(() => tables.value.find((table) => table.statsWarning)?.statsWarning || '')
const searchText = ref('')

const filteredTables = computed(() => {
  if (!searchText.value) return tables.value
  const keyword = searchText.value.toLowerCase()
  return tables.value.filter((table) => table.tableName.toLowerCase().includes(keyword))
})

const loadTables = async () => {
  tableLoading.value = true
  const res = await httpApis.getChTablesApi()
  tableLoading.value = false
  if (!res) {
    tableError.value = '表信息读取失败，请重试'
    return
  }
  tableError.value = ''
  tables.value = res.data ?? []
}

// ========== 详情抽屉 ==========
const drawerVisible = ref(false)
const currentTable = ref('')
const currentTableRow = computed(() => filteredTables.value.find((table) => table.tableName === currentTable.value) ?? null)
const currentTableSubtitle = computed(() => {
  const row = currentTableRow.value
  if (!row) return ''
  const parts = [row.engine, row.activeRows == null ? null : `${formatNum(row.activeRows)} 行`, row.diskBytes == null ? null : formatSize(row.diskBytes)]
  return parts.filter(Boolean).join(' · ')
})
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
  void loadColumns()
}

const onTabChange = (tab) => {
  if (tab === 'columns' && !chColumns.value.length) void loadColumns()
  if (tab === 'data' && !dataLoaded) void loadData()
  if (tab === 'createSql' && !createSql.value) void loadCreateSql()
}

const loadColumns = async () => {
  columnsLoading.value = true
  const version = detailVersion
  const res = await httpApis.getChColumnsApi(currentTable.value)
  columnsLoading.value = false
  if (version !== detailVersion) return
  if (res) chColumns.value = res.data ?? []
}

const loadData = async () => {
  dataLoading.value = true
  const version = detailVersion
  const params = { ...dataQuery }
  if (!params.filterColumn) { delete params.filterColumn; delete params.filterValue; delete params.filterMode }
  if (!params.filterMode) delete params.filterMode
  if (!params.orderByColumn) { delete params.orderByColumn; delete params.isAsc }
  const res = await httpApis.getChDataApi(currentTable.value, params)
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

const loadCreateSql = async () => {
  const version = detailVersion
  const res = await httpApis.getChCreateSqlApi(currentTable.value)
  if (version !== detailVersion) return
  if (res?.data) createSql.value = res.data.createSql ?? ''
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
  try { const parsed = JSON.parse(content); content = JSON.stringify(parsed, null, 2) } catch { /* 非JSON单元格保持原值。 */ }
  cellPreviewContent.value = content
  cellPreviewVisible.value = true
}

const rowDetailVisible = ref(false)
const rowDetailData = ref([])

const openRowDetail = (row) => {
  rowDetailData.value = tableData.value.columns.map((col) => ({ column: col, value: row[col] }))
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

// ========== 复制 ==========
const toTextTable = (headers, rows) => {
  const lines = [headers.join(' | '), headers.map((h) => '-'.repeat(h.length)).join(' | ')]
  for (const row of rows) lines.push(headers.map((h) => String(row[h] ?? '')).join(' | '))
  return lines.join('\n')
}

const copyAllTables = () => {
  const displayHeaders = ['表名', '引擎', '行数', '磁盘大小', '分区数', '排序键']
  const rows = tables.value.map((table) => ({
    表名: table.tableName, 引擎: table.engine, 行数: table.activeRows,
    磁盘大小: table.diskBytes == null ? '未提供' : formatSize(table.diskBytes),
    分区数: table.partitionCount ?? '不可用', 排序键: table.sortingKey,
  }))
  copyToClipboard(toTextTable(displayHeaders, rows))
}

const copyColumns = () => {
  const displayHeaders = ['列名', '类型', '默认类型', '默认表达式', '排序键', '主键', '分区键']
  const rows = chColumns.value.map((col) => ({
    列名: col.columnName, 类型: col.columnType, 默认类型: col.defaultKind,
    默认表达式: col.defaultExpression, 排序键: col.isInSortingKey ? 'Y' : '',
    主键: col.isInPrimaryKey ? 'Y' : '', 分区键: col.isInPartitionKey ? 'Y' : '',
  }))
  copyToClipboard(`Table: ${currentTable.value}\n${toTextTable(displayHeaders, rows)}`)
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
  const results = await Promise.all([httpApis.getChColumnsApi(name), httpApis.getChCreateSqlApi(name)])
  fullInfoLoading.value = false
  if (version !== detailVersion) return
  const [colRes, sqlRes] = results
  if (!colRes || !sqlRes) return
  const colHeaders = ['列名', '类型', '默认类型', '默认表达式', '排序键', '主键', '分区键']
  const colRows = colRes.data.map((col) => ({
    列名: col.columnName, 类型: col.columnType, 默认类型: col.defaultKind,
    默认表达式: col.defaultExpression, 排序键: col.isInSortingKey ? 'Y' : '',
    主键: col.isInPrimaryKey ? 'Y' : '', 分区键: col.isInPartitionKey ? 'Y' : '',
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
    ok: diffs.filter((d) => d.status === 'ok').length,
    missing: diffs.filter((d) => d.status === 'missing').length,
    drift: diffs.filter((d) => d.status === 'drift').length,
  }
})

const mvSummary = computed(() => {
  const mvs = schemaDiff.value?.mvDiffs ?? []
  return {
    total: mvs.length,
    ok: mvs.filter((d) => d.status === 'ok').length,
    missing: mvs.filter((d) => d.status === 'missing').length,
    drift: mvs.filter((d) => d.status === 'drift').length,
  }
})

const loadDdlContent = async () => {
  loading.value = true
  const res = await httpApis.getChDdlContentApi()
  loading.value = false
  if (!res?.data) return
  ddlContent.value = res.data.content
  ddlDatabase.value = res.data.database
}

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

const copySchemaTable = (table) => {
  const colHeaders = ['列名', '类型', '默认类型', '默认表达式']
  const colRows = table.columns.map((col) => ({
    列名: col.name, 类型: col.type, 默认类型: col.defaultKind, 默认表达式: col.defaultExpression,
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
  for (const table of schemaSnapshot.value.tables) {
    const colHeaders = ['列名', '类型', '默认类型', '默认表达式']
    const colRows = table.columns.map((col) => ({
      列名: col.name, 类型: col.type, 默认类型: col.defaultKind, 默认表达式: col.defaultExpression,
    }))
    parts.push(
      `## ${table.tableName}`,
      `Engine: ${table.engineFull} | Partition: ${table.partitionKey} | Order: ${table.sortingKey}${table.ttlExpression ? ' | TTL: ' + table.ttlExpression : ''}`,
      toTextTable(colHeaders, colRows), '',
    )
  }
  copyToClipboard(parts.join('\n'))
}

// ========== 通用 ==========
const formatSize = (bytes) => {
  const value = Number(bytes)
  if (!value || !isFinite(value)) return '0'
  if (value < 1024) return value + ' B'
  if (value < 1024 * 1024) return (value / 1024).toFixed(1) + ' KB'
  if (value < 1024 * 1024 * 1024) return (value / 1024 / 1024).toFixed(1) + ' MB'
  return (value / 1024 / 1024 / 1024).toFixed(2) + ' GB'
}

const refresh = () => {
  if (viewMode.value === 'tables') void loadTables()
  else { void loadDdlContent(); ddlSubView.value = '' }
}

onMounted(() => {
  void loadTables()
  void loadDdlContent()
})
</script>
