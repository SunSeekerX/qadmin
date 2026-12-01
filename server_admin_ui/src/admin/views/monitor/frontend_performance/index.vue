<template>
  <div class="app-container relative flex flex-col gap-2.5 min-h-0" :class="(view === 'summary' || view === 'events') && !isMobile ? 'md:h-full' : ''">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :applied-key="applied"
      :quick-options="viewQuickOptions"
      :quick-value="view"
      quick-label="视图"
      :show-form="view !== 'coverage'"
      @quick-change="switchView"
      @submit="search"
    >
      <template #headerRight>
        <AdminStatusDot v-if="config && !config.enabled" type="warning" label="性能数据接收已暂停" />
        <span
          v-if="view !== 'coverage' && summary.capabilities?.pendingHours != null"
          class="text-[var(--el-text-color-secondary)] tabular-nums"
        >待聚合 {{ summary.capabilities.pendingHours }}h</span>
        <span
          v-if="view !== 'coverage' && lastLoaded"
          class="text-[var(--el-text-color-secondary)] tabular-nums"
        >更新于 {{ formatDateTime(lastLoaded) }}</span>
        <el-button v-if="view !== 'coverage'" icon="Refresh" :loading="loading" @click="refresh">刷新</el-button>
        <el-button v-if="hasPermi('monitor:frontend:edit')" icon="Setting" @click="openConfig">监控设置</el-button>
        <el-button @click="showAlerts">告警记录</el-button>
      </template>

      <el-select v-model="filters.project" filterable allow-create default-first-option placeholder="项目" aria-label="项目" data-filter-ignore class="!field-w-36" @change="search">
        <el-option v-for="project in projects" :key="project.id" :value="project.id" :label="project.name" />
      </el-select>
      <el-select v-model="filters.app" class="!field-w-28" aria-label="应用入口" @change="search">
        <el-option value="" label="全部入口" />
        <el-option value="admin" label="管理后台" />
        <el-option value="client" label="用户端" />
      </el-select>
      <el-select v-model="filters.environment" class="!field-w-32" filterable allow-create default-first-option aria-label="环境" data-filter-default="生产环境" @change="search">
        <el-option value="production" label="生产环境" />
        <el-option value="development" label="开发环境" />
        <el-option value="staging" label="预发布环境" />
      </el-select>
      <el-select v-model="filters.metric" filterable class="!field-w-44" aria-label="性能指标" data-filter-ignore @change="search">
        <el-option v-for="item in perfModel.metrics" :key="item.value" :value="item.value" :label="item.label" />
      </el-select>
      <el-select v-model="filters.hours" filterable class="!field-w-28" aria-label="时间范围" data-filter-default="24 小时" @change="search">
        <el-option v-for="item in availableTimes" :key="item.value" :value="item.value" :label="item.label" />
      </el-select>
      <el-select v-model="filters.pageSize" clearable filterable allow-create default-first-option placeholder="全部页大小" aria-label="记录的页大小" class="!field-w-36" @change="search">
        <el-option :value="0" label="未指定 (0)" />
        <el-option v-for="size in pageSizes" :key="size" :value="size" :label="size + ' 行'" />
      </el-select>
      <el-input v-model="filters.route" placeholder="页面路由模板" aria-label="页面路由模板" clearable class="!field-w-48" @keyup.enter="search" />
      <el-input v-model="filters.action" placeholder="操作名称" aria-label="操作名称" clearable class="!field-w-36" @keyup.enter="search" />
      <el-input v-model="filters.release" placeholder="构建版本" aria-label="构建版本" clearable class="!field-w-36" @keyup.enter="search" />
      <el-select v-model="filters.device" filterable clearable placeholder="全部设备" aria-label="设备" class="!field-w-28" @change="search">
        <el-option v-for="item in perfModel.devices" :key="item.value" :value="item.value" :label="item.label" />
      </el-select>
      <el-select v-model="filters.browser" filterable allow-create default-first-option clearable placeholder="全部浏览器" aria-label="浏览器" class="!field-w-32" @change="search">
        <el-option v-for="browser in browsers" :key="browser" :value="browser" :label="browser" />
      </el-select>
      <el-select v-if="view === 'events'" v-model="sampleClass" class="!field-w-32" aria-label="采样类别" data-filter-default="慢事件诊断" @change="search">
        <el-option value="diagnostic" label="慢事件诊断" />
        <el-option value="baseline" label="基础样本" />
        <el-option value="" label="全部样本" />
      </el-select>

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">查询</el-button>
        <el-button icon="RefreshLeft" @click="reset">重置</el-button>
      </template>
    </AdminFilterBar>

    <template v-if="view !== 'coverage'">
      <el-alert v-if="error" :title="error" type="error" :closable="false" show-icon class="shrink-0" />
      <el-alert v-if="view !== 'events' && summary.capabilities?.trendTruncated" title="趋势数据达到返回上限，当前图表不完整，请缩短时段或增加筛选条件。" type="warning" :closable="false" show-icon class="shrink-0" />
      <el-alert v-if="view !== 'events' && summary.capabilities?.releaseTruncated" title="版本数据达到返回上限，仅展示样本数靠前的组合，请增加筛选后再比较。" type="warning" :closable="false" show-icon class="shrink-0" />
      <el-alert v-if="view !== 'events' && rollupFailures.length" title="部分小时聚合失败，当前统计可能不完整" type="error" :closable="false" show-icon class="shrink-0">
        <template #default>
          <div v-for="failure in rollupFailures" :key="failure.hour" class="break-words">{{ formatDateTime(failure.hour) }}: {{ failure.error }}</div>
        </template>
      </el-alert>

      <template v-if="view === 'summary'">
        <el-alert v-if="breaches.length" type="warning" :closable="false" show-icon class="shrink-0">
          <template #title>
            <div class="flex flex-wrap items-center gap-2">
              <span>最近完整窗口 {{ breaches.length }} 项指标持续超标</span>
              <el-button plain type="warning" @click="showAlerts">查看超标项</el-button>
            </div>
          </template>
        </el-alert>

        <Pagination
          class="shrink-0"
          v-model:page="summaryPage"
          v-model:limit="summaryLimit"
          :page-sizes="pageSizes"
          :total="summary.total"
          :auto-scroll="false"
          storage-key="monitor:frontend:summary"
          @pagination="paginateSummary"
        />
        <div class="md:flex-1 md:min-h-0">
          <VirtualTable
            ref="summaryTable"
            v-loading="loading"
            :data="summary.rows"
            :height="isMobile ? '80dvh' : '100%'"
            class="monitor-table"
            :default-sort="{ prop: 'p95', order: 'descending' }"
            empty-text="当前筛选暂无基础样本"
            @sort-change="sortSummary"
            @cell-click="onSummaryClick"
          >
            <VirtualTableColumn label="页面 / 操作" min-width="175">
              <template #default="{ row }">
                <div class="flex flex-col min-w-0">
                  <CopyText :value="row.route" nowrap />
                  <CopyText :value="row.action" placeholder="页面级指标" class="text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="入口 · 设备 / 版本" min-width="145">
              <template #default="{ row }">
                <div class="flex flex-col min-w-0">
                  <span class="truncate">{{ perfModel.appLabel(row.app) }} · {{ perfModel.deviceLabel(row.device) }} / {{ row.browser || '未提供' }}</span>
                  <CopyText :value="row.release" placeholder="未提供版本" class="font-mono text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn :prop="sampleSortField" label="样本 / 页大小" width="126" sortable="custom">
              <template #header>
                <el-dropdown trigger="click" :persistent="false" @command="changeSampleSort" @click.stop>
                  <span class="inline-flex items-center gap-0.5 cursor-pointer" @click.stop>
                    <span>{{ sampleSortField === 'pageSize' ? '页大小' : '基础样本' }}</span>
                    <span class="opacity-80" aria-hidden="true">▾</span>
                  </span>
                  <template #dropdown>
                    <el-dropdown-menu>
                      <el-dropdown-item command="count">按基础样本排序</el-dropdown-item>
                      <el-dropdown-item command="pageSize">按记录页大小排序</el-dropdown-item>
                    </el-dropdown-menu>
                  </template>
                </el-dropdown>
              </template>
              <template #default="{ row }">
                <div class="flex flex-col items-start min-w-0">
                  <TableMetric :value="row.count" />
                  <CopyText :value="perfModel.pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" class="text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn prop="p75" :label="'P75' + unitLabel" width="112" sortable="custom">
              <template #default="{ row }"><CopyText :value="perfModel.metricText(row.p75, applied.metric)" :copy-value="row.p75" class="font-mono tabular-nums" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn prop="p95" :label="'P95' + unitLabel" width="112" sortable="custom">
              <template #default="{ row }"><CopyText :value="perfModel.metricText(row.p95, applied.metric)" :copy-value="row.p95" class="font-mono tabular-nums" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn prop="max" :label="'最大值' + unitLabel" width="118" sortable="custom">
              <template #default="{ row }"><CopyText :value="perfModel.metricText(row.max, applied.metric)" :copy-value="row.max" class="font-mono tabular-nums" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn prop="poorCount" label="超标数" width="92" sortable="custom">
              <template #default="{ row }"><TableMetric :value="row.poorCount" /></template>
            </VirtualTableColumn>
            <VirtualTableColumn v-if="applied.metric === 'http'" :prop="httpErrorSortField" label="失败 / 率" width="124" sortable="custom">
              <template #header>
                <el-dropdown trigger="click" :persistent="false" @command="changeHttpErrorSort" @click.stop>
                  <span class="inline-flex items-center gap-0.5 cursor-pointer" @click.stop>
                    <span>{{ httpErrorSortField === 'errorRate' ? '失败率' : '失败请求' }}</span>
                    <span class="opacity-80" aria-hidden="true">▾</span>
                  </span>
                  <template #dropdown>
                    <el-dropdown-menu>
                      <el-dropdown-item command="errorCount">按失败请求排序</el-dropdown-item>
                      <el-dropdown-item command="errorRate">按失败率排序</el-dropdown-item>
                    </el-dropdown-menu>
                  </template>
                </el-dropdown>
              </template>
              <template #default="{ row }">
                <div class="flex flex-col items-start min-w-0">
                  <TableMetric :value="row.errorCount" />
                  <CopyText :value="perfModel.errorRateText(row.errorRate)" :copy-value="row.errorRate" class="font-mono tabular-nums text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" width="102" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'">
              <template #default>
                <div class="table-action-row">
                  <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="events">查看样本</button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </template>

      <TrendPanel v-else-if="view === 'trends'" v-loading="loading" :trend="summary.trend" :releases="summary.releases" :metric="applied.metric" />

      <template v-else-if="view === 'events'">
        <Pagination
          class="shrink-0"
          v-model:page="eventPage"
          v-model:limit="eventLimit"
          :page-sizes="pageSizes"
          :total="events.total"
          :auto-scroll="false"
          storage-key="monitor:frontend:events"
          @pagination="paginateEvents"
        />
        <div class="md:flex-1 md:min-h-0">
          <VirtualTable
            ref="eventTable"
            v-loading="loading"
            :data="events.rows"
            :height="isMobile ? '80dvh' : '100%'"
            class="monitor-table"
            :default-sort="{ prop: 'value', order: 'descending' }"
            empty-text="此筛选范围暂无明细"
            @sort-change="sortEvents"
            @cell-click="onEventClick"
          >
            <VirtualTableColumn prop="occurredAt" label="发生时间" :width="timeColumnWidth" sortable="custom">
              <template #default="{ row }">
                <CopyText :value="row.occurredAt ? formatDateTime(row.occurredAt) : ''" class="font-mono tabular-nums" nowrap />
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="页面 / 操作" min-width="190">
              <template #default="{ row }">
                <div class="flex flex-col min-w-0">
                  <CopyText :value="row.route" nowrap />
                  <CopyText :value="row.action" placeholder="页面级指标" class="text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn prop="value" :label="'数值' + unitLabel" width="125" sortable="custom">
              <template #default="{ row }"><CopyText :value="perfModel.metricText(row.value, row.metric)" :copy-value="row.value" class="font-mono tabular-nums" nowrap /></template>
            </VirtualTableColumn>
            <VirtualTableColumn label="入口 / 采样" min-width="140">
              <template #default="{ row }">
                <div class="flex flex-col min-w-0">
                  <span>{{ perfModel.appLabel(row.app) }}</span>
                  <span class="text-[var(--el-text-color-secondary)] truncate">{{ row.sampleClass === 'baseline' ? '基础样本' : '额外诊断' }} · {{ samplingText(row) }}</span>
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="设备 / 页大小" min-width="140">
              <template #default="{ row }">
                <div class="flex flex-col min-w-0">
                  <span class="truncate">{{ perfModel.deviceLabel(row.device) }} / {{ row.browser || '未提供' }}</span>
                  <CopyText :value="perfModel.pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" class="text-[var(--el-text-color-secondary)]" nowrap />
                </div>
              </template>
            </VirtualTableColumn>
            <VirtualTableColumn label="版本" min-width="135">
              <template #default="{ row }"><CopyText :value="row.release" placeholder="未提供版本" class="font-mono" nowrap /></template>
            </VirtualTableColumn>
            <!-- 操作列纯 HTML button + 整格事件委托，机制见 libs/table_popper.js -->
            <VirtualTableColumn label="操作" width="88" align="left" class-name="table-action-cell" :fixed="isMobile ? false : 'right'">
              <template #default>
                <div class="table-action-row">
                  <button type="button" :class="btn({ plain: true, type: 'primary' })" data-act="detail">详情</button>
                </div>
              </template>
            </VirtualTableColumn>
          </VirtualTable>
        </div>
      </template>
    </template>

    <section v-else class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] p-4 max-w-4xl leading-relaxed space-y-3">
      <p class="m-0">管理端默认全量采集基础指标，用户端默认按会话采样 10%。开发环境独立展示。慢事件有单独限额，不混入百分位和发生率统计。本系统不录制会话回放。</p>
      <p class="m-0">INP 测量交互到下一次画面更新，不能代表接口和业务执行完成。页面就绪和业务操作计时需要在内容更新完成后显式结束。HTTP 明细需结合阶段区分完整响应、流式响应头、取消或失败。</p>
      <p class="m-0">LCP、INP、CLS 按文档导航生命周期采集，归属首次进入的页面，页大小记为未指定 (0)。它们不是每个 SPA 子路由各自独立的指标。SPA 切页请看页面就绪、业务操作、长任务和慢动画帧，这些按实际发生的路由与页大小分析。</p>
      <p class="m-0">HTTP 失败率只统计基础样本中的完整请求，失败包含网络失败、超时、HTTP 错误和业务错误。用户主动取消和流式响应头计时归为诊断，不纳入基础失败率。非 HTTP 指标不显示失败率，缺失数据不按 0 计算。</p>
      <p class="m-0">长任务和慢动画帧仅在浏览器支持对应 Performance API 时采集。没有数据可能是无交互、不支持、未被抽样或未上报，不表示耗时为 0。每条事件详情保留浏览器报告的能力列表。</p>
      <p class="m-0">性能明细保留 30 天，小时聚合保留 180 天。聚合先去重，再合并直方图计算百分位，不平均百分位。使用 1% 对数桶，接近阈值时请回查明细。耗时桶上界偏差不超过 0.01 * (原值 + 1 ms)，CLS 不超过 0.01 * (原值 + 0.001)，估计值均受实际最大值约束。当前小时聚合会短暂滞后，超标数同样为近似值。</p>
      <p class="m-0">路由、版本、设备和分页大小适合解释性能变化。组件数和 DOM 数量仅为线索，优化验收还要比较真实操作耗时。浏览器主线程已经卡死时无法实时上报，记录可能在恢复后才出现。</p>
      <p v-if="summary.capabilities" class="m-0 text-[var(--el-text-color-secondary)]">
        当前查询来源：小时基础样本聚合；按 UTC 小时桶筛选。
        <span v-if="summary.capabilities.pendingHours != null">待处理小时 {{ summary.capabilities.pendingHours }}。</span>
        <span v-if="summary.capabilities.aggregationIntervalSeconds != null">后台每 {{ summary.capabilities.aggregationIntervalSeconds }} 秒处理，积压时延迟增加。</span>
      </p>
    </section>

    <ConfigDialog v-model="configVisible" @saved="configSaved" />

    <!-- 性能告警记录弹窗 -->
    <el-dialog
      v-model="alertsVisible"
      title="性能告警记录"
      class="admin-dialog-table"
      width="min(1360px, calc(100vw - 48px))"
      align-center
      append-to-body
      destroy-on-close
    >
      <AdminFilterBar
        :show-form="false"
        :quick-options="alertStateQuickOptions"
        :quick-value="alertState"
        quick-label="状态"
        @quick-change="onAlertStateQuickChange"
      >
        <template #headerRight>
          <el-button icon="Refresh" :loading="alertsLoading" @click="loadAlerts">刷新记录</el-button>
        </template>
      </AdminFilterBar>
      <el-alert v-if="alertError" :title="alertError" type="error" :closable="false" show-icon class="shrink-0" />
      <Pagination
        class="shrink-0"
        v-model:page="alertPage"
        v-model:limit="alertLimit"
        :page-sizes="pageSizes"
        :total="alertTotal"
        storage-key="monitor:frontend:alerts"
        :auto-scroll="false"
        @pagination="paginateAlerts"
      />
      <div class="flex-1 min-h-0">
        <VirtualTable v-loading="alertsLoading" :data="alertRows" height="100%" empty-text="当前筛选暂无告警记录">
          <VirtualTableColumn label="页面 / 操作" min-width="220">
            <template #default="{ row }">
              <div class="flex flex-col min-w-0">
                <CopyText :value="row.route" nowrap />
                <CopyText :value="row.action" placeholder="页面级指标" class="text-[var(--el-text-color-secondary)]" nowrap />
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="入口 / 页大小" width="130">
            <template #default="{ row }">
              <div class="flex flex-col min-w-0">
                <span>{{ perfModel.appLabel(row.app) }}</span>
                <CopyText :value="perfModel.pageSizeLabel(row.pageSize)" :copy-value="row.pageSize" class="text-[var(--el-text-color-secondary)]" nowrap />
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="指标" width="125">
            <template #default="{ row }">{{ perfModel.metricLabel(row.metric) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="状态" width="108" align="center">
            <template #default="{ row }">
              <AdminStatusDot
                :type="row.state === 'breach' ? 'danger' : 'success'"
                :label="row.state === 'breach' ? '持续超标' : '已恢复'"
              />
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="样本数" width="92" align="right">
            <template #default="{ row }"><TableMetric :value="row.count" /></template>
          </VirtualTableColumn>
          <VirtualTableColumn label="P75 / 阈值" min-width="165">
            <template #default="{ row }">
              <div class="flex flex-col items-start min-w-0 font-mono tabular-nums">
                <CopyText :value="perfModel.metricText(row.p75, row.metric)" :copy-value="row.p75" nowrap />
                <span class="text-[var(--el-text-color-secondary)]">阈值 {{ perfModel.metricText(row.threshold, row.metric) }}</span>
              </div>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="最近更新 / 窗口结束" :width="timeColumnWidth + 44">
            <template #default="{ row }">
              <div class="flex flex-col items-start gap-0.5 py-0.5">
                <div class="flex items-center gap-1.5 w-max max-w-full whitespace-nowrap">
                  <span class="w-8 shrink-0 text-[var(--el-text-color-secondary)]">更新</span>
                  <CopyText :value="row.updatedAt ? formatDateTime(row.updatedAt) : ''" class="font-mono tabular-nums" nowrap />
                </div>
                <div class="flex items-center gap-1.5 w-max max-w-full whitespace-nowrap">
                  <span class="w-8 shrink-0 text-[var(--el-text-color-secondary)]">窗口</span>
                  <CopyText :value="row.windowEnd ? formatDateTime(row.windowEnd) : ''" class="font-mono tabular-nums" nowrap />
                </div>
              </div>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
      <template #footer>
        <el-button @click="alertsVisible = false">关闭</el-button>
      </template>
    </el-dialog>

    <!-- 性能事件详情抽屉 -->
    <AdminDetailDrawer
      v-model="eventDetailVisible"
      title="性能事件详情"
      :subtitle="selected ? `${perfModel.metricLabel(selected.metric)} · ${perfModel.metricText(selected.value, selected.metric)}` : ''"
      size="820px"
      :items="events.rows"
      :current-item="selected"
      row-key="id"
      @navigate="row => { selected = row }"
    >
      <template v-if="selected" #badge>
        <AdminStatusDot
          :type="selected.sampleClass === 'baseline' ? 'primary' : 'warning'"
          :label="selected.sampleClass === 'baseline' ? '基础样本' : '额外诊断'"
        />
      </template>

      <template v-if="selected">
        <AdminKvGrid title="事件上下文" :items="selectedMetaItems" />
        <AdminCodeViewer v-if="selected.durationParts != null" title="阶段耗时 (ms)" :value="selected.durationParts" default-tree max-height="280px" />
        <AdminCodeViewer v-if="selected.attribution != null" title="归因信息" :value="selected.attribution" default-tree max-height="360px" />
      </template>

      <template #footer-left>
        <el-button v-if="selected" icon="CopyDocument" @click="copyDetail">复制完整详情</el-button>
      </template>
      <template #footer>
        <el-button @click="eventDetailVisible = false">关闭</el-button>
      </template>
    </AdminDetailDrawer>
  </div>
</template>

<script setup>
import { computed, onActivated, onBeforeUnmount, onDeactivated, onMounted, ref, watch } from 'vue'

import AdminCodeViewer from '@/admin/components/admin_code_viewer.vue'
import AdminDetailDrawer from '@/admin/components/admin_detail_drawer.vue'
import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminKvGrid from '@/admin/components/admin_kv_grid.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import Pagination from '@/admin/components/Pagination/index.vue'
import TableMetric from '@/admin/components/table_metric/index.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { copyToClipboard } from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { checkPermi } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { beginFrontendAction, captureFrontendContext, markFrontendRouteReady } from '@/shared/libs/frontend_observability.js'
import { formatDateTime } from '@/shared/libs/lib.js'
import ConfigDialog from './config_dialog.vue'
import { getFrontendAlerts, getFrontendConfig, getFrontendEvents, getFrontendSummary } from './http_api.js'
import { useMobile } from './layout.js'
import * as perfModel from './model.js'
import TrendPanel from './trend_panel.vue'

const { isMobile } = useMobile()
const hasPermi = (value) => checkPermi([value])
const appStore = useAppStore()
const { btn } = useTablePopper(computed(() => appStore.size))
const timeColumnWidth = ref(230)
const viewQuickOptions = [
  { value: 'summary', label: '页面排行' },
  { value: 'trends', label: '趋势与版本' },
  { value: 'events', label: '事件明细' },
  { value: 'coverage', label: '采集说明' },
]
const alertStateQuickOptions = [
  { value: '', label: '全部状态' },
  { value: 'breach', label: '持续超标', dot: 'danger' },
  { value: 'healthy', label: '已恢复', dot: 'success' },
]

const view = ref('summary')
const filters = ref(perfModel.defaultFilters())
const applied = ref(perfModel.defaultFilters())
const config = ref(null)
const configVisible = ref(false)
const summary = ref({ rows: [], total: 0, trend: [], releases: [], alerts: [], capabilities: null })
const events = ref({ rows: [], total: 0 })
const breaches = computed(() => (summary.value?.alerts ?? []).filter((row) => row.state === 'breach'))
const alertRows = ref([])
const alertPage = ref(1)
const alertLimit = ref(pagePref.initPageSize('monitor:frontend:alerts', 30))
const alertTotal = ref(0)
const alertsLoading = ref(false)
const alertState = ref('')
const alertError = ref('')
let alertGeneration = 0
let previousAlertLimit = alertLimit.value
const rollupFailures = computed(() => summary.value?.capabilities?.rollupErrors ?? [])
const summaryPage = ref(1)
const eventPage = ref(1)
const summaryLimit = ref(pagePref.initPageSize('monitor:frontend:summary', 30))
const eventLimit = ref(pagePref.initPageSize('monitor:frontend:events', 30))
const summarySort = ref({ sort: 'p95', order: 'desc' })
const eventSort = ref({ sort: 'value', order: 'desc' })
const sampleSortField = ref('count')
const httpErrorSortField = ref('errorCount')
const sampleClass = ref('diagnostic')
const appliedSample = ref('diagnostic')
const loading = ref(false)
const error = ref('')
const lastLoaded = ref(null)
const summaryTable = ref(null)
const eventTable = ref(null)
const pageSizes = pagePref.pageSizes
const projects = computed(() => config.value?.projects ?? [{ id: 'qadmin', name: 'qadmin' }])
const availableTimes = computed(() => perfModel.times.filter((item) => view.value !== 'events' || item.value <= 720))
const unitLabel = computed(() => perfModel.metricUnit(applied.value.metric) ? ` (${perfModel.metricUnit(applied.value.metric)})` : '')
const browsers = ['Chrome', 'Edge', 'Firefox', 'Safari', 'Opera', 'Other']
const selected = ref(null)
const eventDetailVisible = ref(false)
const alertsVisible = ref(false)

const samplingText = (row) => row.sampleRate == null ? '未提供' : `${Math.round(row.sampleRate * 10000) / 100}%`

const selectedMetaItems = computed(() => {
  const row = selected.value
  if (!row) return []
  const projectName = projects.value.find((project) => project.id === row.project)?.name || row.project
  const caps = Array.isArray(row.capabilities) ? (row.capabilities.length ? row.capabilities.join(', ') : '未提供能力信息') : row.capabilities
  return [
    { label: '指标', value: perfModel.metricLabel(row.metric) },
    { label: '数值', value: perfModel.metricText(row.value, row.metric), valueClass: 'font-mono tabular-nums' },
    { label: '发生时间', value: row.occurredAt ? formatDateTime(row.occurredAt) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '最近更新', value: row.updatedAt ? formatDateTime(row.updatedAt) : '', valueClass: 'font-mono tabular-nums', nowrap: true },
    { label: '项目', value: projectName },
    { label: '应用入口', value: perfModel.appLabel(row.app) },
    { label: '环境', value: row.environment },
    { label: '构建版本', value: row.release, valueClass: 'font-mono' },
    { label: '页面模板', value: row.route, valueClass: 'font-mono', span: 2 },
    { label: '操作', value: row.action, valueClass: 'font-mono', span: 2 },
    { label: '设备', value: perfModel.deviceLabel(row.device) },
    { label: '浏览器', value: row.browser },
    { label: '样本类别', value: row.sampleClass === 'baseline' ? '基础样本' : '额外诊断' },
    { label: '基础采样率', value: samplingText(row), valueClass: 'font-mono tabular-nums' },
    { label: '记录的页大小', value: perfModel.pageSizeLabel(row.pageSize) },
    { label: 'HTTP 状态', value: row.status, valueClass: 'font-mono tabular-nums' },
    { label: '请求关联 ID', value: row.requestId, valueClass: 'font-mono' },
    { label: '后端 Trace', value: row.traceId, valueClass: 'font-mono' },
    { label: '会话 ID', value: row.sessionId, valueClass: 'font-mono' },
    { label: '事件 ID', value: row.id, valueClass: 'font-mono' },
    { label: '浏览器采集能力', value: caps, span: 2 },
  ]
})

let generation = 0
let alive = true
let reactivated = false
let previousSummaryLimit = summaryLimit.value
let previousEventLimit = eventLimit.value

const paginateSummary = () => { if (previousSummaryLimit !== summaryLimit.value) summaryPage.value = 1; previousSummaryLimit = summaryLimit.value; return loadSummary() }
const paginateEvents = () => { if (previousEventLimit !== eventLimit.value) eventPage.value = 1; previousEventLimit = eventLimit.value; return loadEvents() }

const loadSummary = async () => {
  const token = ++generation
  const context = { ...captureFrontendContext(), pageSize: summaryLimit.value }
  const measurement = beginFrontendAction('frontend_performance.summary', context)
  loading.value = true
  error.value = ''
  const response = await getFrontendSummary({ ...applied.value, ...summarySort.value, page: summaryPage.value, limit: summaryLimit.value })
  if (token !== generation || !alive) { measurement.cancel(); return }
  loading.value = false
  if (response?.code !== 200 || !response.data) { measurement.cancel(); error.value = response?.msg || '性能聚合读取失败，请重试'; return }
  summary.value = {
    rows: response.data.rows ?? [],
    total: response.data.total ?? 0,
    trend: response.data.trend ?? [],
    releases: response.data.releases ?? [],
    alerts: response.data.alerts ?? [],
    capabilities: response.data.capabilities ?? null,
  }
  lastLoaded.value = Date.now()
  await measurement.end()
  if (token === generation && alive) void markFrontendRouteReady(context)
}

const loadEvents = async () => {
  const token = ++generation
  const context = { ...captureFrontendContext(), pageSize: eventLimit.value }
  const measurement = beginFrontendAction('frontend_performance.events', context)
  loading.value = true
  error.value = ''
  const response = await getFrontendEvents({ ...applied.value, sampleClass: appliedSample.value, ...eventSort.value, page: eventPage.value, limit: eventLimit.value })
  if (token !== generation || !alive) { measurement.cancel(); return }
  loading.value = false
  if (response?.code !== 200 || !response.data) { measurement.cancel(); error.value = response?.msg || '事件明细读取失败，请重试'; return }
  events.value = {
    rows: response.data.rows ?? [],
    total: response.data.total ?? 0,
  }
  lastLoaded.value = Date.now()
  await measurement.end()
  if (token === generation && alive) void markFrontendRouteReady(context)
}

const refresh = () => view.value === 'events' ? loadEvents() : loadSummary()

const search = () => {
  let pageSize
  try { pageSize = perfModel.parsePageSizeFilter(filters.value.pageSize) }
  catch (failure) { error.value = failure.message; return }
  applied.value = { ...filters.value, pageSize }
  appliedSample.value = sampleClass.value
  summaryPage.value = eventPage.value = 1
  summary.value = { rows: [], total: 0, trend: [], releases: [], alerts: [], capabilities: null }
  events.value = { rows: [], total: 0 }
  lastLoaded.value = null
  return refresh()
}

const reset = () => { filters.value = perfModel.defaultFilters(); sampleClass.value = 'diagnostic'; return search() }

const switchView = (next) => {
  view.value = next
  if (next === 'coverage') { generation++; loading.value = false; return }
  if (next === 'events' && filters.value.hours > 720) filters.value.hours = 720
  return search()
}

const sortSummary = ({ prop, order }) => {
  summarySort.value = order ? { sort: prop, order: order === 'ascending' ? 'asc' : 'desc' } : { sort: 'p95', order: 'desc' }
  summaryPage.value = 1
  return loadSummary()
}

const changeSampleSort = (field) => {
  sampleSortField.value = field
  const order = summarySort.value.order === 'asc' ? 'ascending' : 'descending'
  if (summaryTable.value) Promise.resolve().then(() => summaryTable.value?.sort(field, order))
  else void sortSummary({ prop: field, order })
}

const changeHttpErrorSort = (field) => {
  httpErrorSortField.value = field
  const order = summarySort.value.order === 'asc' ? 'ascending' : 'descending'
  if (summaryTable.value) Promise.resolve().then(() => summaryTable.value?.sort(field, order))
  else void sortSummary({ prop: field, order })
}

const sortEvents = ({ prop, order }) => {
  eventSort.value = order ? { sort: prop, order: order === 'ascending' ? 'asc' : 'desc' } : { sort: 'value', order: 'desc' }
  eventPage.value = 1
  return loadEvents()
}

const onSummaryClick = (row, _column, _cell, event) => {
  if (!event.target.closest('[data-act="events"]')) return
  filters.value = { ...applied.value, app: row.app, route: row.route, action: row.action, metric: row.metric, release: row.release, device: row.device, browser: row.browser, pageSize: row.pageSize, hours: Math.min(720, applied.value.hours) }
  sampleClass.value = 'baseline'
  return switchView('events')
}

const onEventClick = (row, _column, _cell, event) => {
  if (!event.target.closest('[data-act="detail"]')) return
  selected.value = row
  eventDetailVisible.value = true
}

const copyDetail = () => copyToClipboard(JSON.stringify(selected.value, null, 2))

const loadAlerts = async () => {
  const token = ++alertGeneration
  alertsLoading.value = true
  alertError.value = ''
  const response = await getFrontendAlerts({ project: applied.value.project, app: applied.value.app, environment: applied.value.environment, state: alertState.value, page: alertPage.value, limit: alertLimit.value })
  if (token !== alertGeneration || !alive || !alertsVisible.value) return
  alertsLoading.value = false
  if (response?.code !== 200 || !response.data) { alertRows.value = []; alertTotal.value = 0; alertError.value = response?.msg || '告警记录读取失败，请重试'; return }
  alertRows.value = response.data.rows ?? []
  alertTotal.value = response.data.total ?? 0
}

const filterAlerts = () => { alertPage.value = 1; return loadAlerts() }
const onAlertStateQuickChange = (value) => { alertState.value = value; void filterAlerts() }
const paginateAlerts = () => { if (previousAlertLimit !== alertLimit.value) alertPage.value = 1; previousAlertLimit = alertLimit.value; return loadAlerts() }
const showAlerts = () => { alertsVisible.value = true; return filterAlerts() }

watch(alertsVisible, (visible) => { if (!visible) { alertGeneration++; alertsLoading.value = false } })
const openConfig = () => { configVisible.value = true }
const configSaved = (value) => { config.value = value; if (view.value !== 'coverage') void refresh() }

onMounted(async () => {
  void loadSummary()
  const response = await getFrontendConfig()
  if (alive && response?.code === 200 && response.data) config.value = response.data
})
onBeforeUnmount(() => { alive = false; generation++; alertGeneration++ })
onDeactivated(() => { generation++; alertGeneration++; loading.value = false; alertsLoading.value = false; alertsVisible.value = false; eventDetailVisible.value = false; reactivated = true })
onActivated(() => { if (reactivated) { reactivated = false; if (view.value !== 'coverage') void refresh() } })
</script>
