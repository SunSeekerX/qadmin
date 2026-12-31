<template>
  <div>
    <!-- 工具栏 -->
    <div class="table-toolbar">
      <div v-filter-scope="{ manual: false }" class="table-toolbar__search">
        <el-input v-model="keyword" placeholder="搜索名称/URL" clearable style="width: calc(200px * var(--admin-field-scale))" />
        <el-select v-model="filterGroup" placeholder="分组" filterable clearable style="--admin-field-w: calc(120px * var(--admin-field-scale)); width: var(--admin-field-w)">
          <el-option v-for="g in store.groups" :key="g.id" :label="g.name" :value="g.id" />
        </el-select>
        <el-select v-model="filterStatus" placeholder="状态" clearable style="--admin-field-w: calc(100px * var(--admin-field-scale)); width: var(--admin-field-w)">
          <el-option label="启用" :value="1" />
          <el-option label="禁用" :value="2" />
          <el-option label="故障" :value="3" />
        </el-select>
        <el-select v-model="filterHealth" placeholder="健康" clearable style="--admin-field-w: calc(100px * var(--admin-field-scale)); width: var(--admin-field-w)">
          <el-option label="健康" :value="1" />
          <el-option label="不健康" :value="0" />
        </el-select>
        <el-button type="primary" :icon="Search" @click="handleQuery">搜索</el-button>
        <el-button :icon="Refresh" @click="handleReset">重置</el-button>
      </div>
      <div class="table-toolbar__actions">
        <el-button type="primary" @click="openDialog()" v-if="hasPermiOr(['biz:proxy:add'])">新增代理</el-button>
        <el-button type="success" @click="openImportDialog" v-if="hasPermiOr(['biz:proxy:add'])">批量导入</el-button>
        <el-popconfirm v-if="hasPermiOr(['biz:proxy:remove'])" :title="`确定删除 ${selectedRows.length} 个代理？`" width="260" @confirm="handleBatchDelete">
          <template #reference>
            <el-button type="danger" :disabled="!selectedRows.length">批量删除</el-button>
          </template>
        </el-popconfirm>
        <el-button @click="handleCheckAll" :loading="checkingAll" v-if="hasPermiOr(['biz:proxy:edit'])">全量健康检查</el-button>
      </div>
    </div>

    <!-- 表格 -->
    <VirtualTable :fit="false" ref="tableRef" :data="filteredList" :row-key="row => row.id" v-loading="store.initLoading" :expand-row-keys="expandedRows" :height="tableMaxHeight" @selection-change="handleSelectionChange" @expand-change="handleExpandChange" border>
      <VirtualTableColumn type="selection" :width="TBL_SELECTION_WIDTH" />
      <VirtualTableColumn type="expand" width="1" :class-name="TBL_EXPAND_HIDDEN_CLASS">
        <template #default="{ row }">
          <div class="px-4 py-3">
            <div v-if="row._contextStats || row._contextUnavailable" class="text-sm">
              <div class="font-medium mb-2">
                Per-Context 统计
                <span v-if="row._contextWorkerId" class="text-sm text-t-muted font-normal ml-2">Worker: {{ row._contextWorkerId }}</span>
              </div>
              <el-alert v-if="row._contextUnavailable" type="warning" :closable="false" title="Per-Context 统计暂不可用（运行态快照获取失败）" />
              <VirtualTable :data="row._contextStats" border v-else-if="row._contextStats.length" max-height="min(400px, 50dvh)">
                <VirtualTableColumn prop="contextKey" label="Context" width="120"  show-overflow-tooltip/>
                <VirtualTableColumn label="动态权重" width="100">
                  <template #default="{ row: s }">{{ s.weight }}</template>
                </VirtualTableColumn>
                <VirtualTableColumn semantic="rate" label="成功率" width="100">
                  <template #default="{ row: s }">{{ (s.successRate * 100).toFixed(1) }}%</template>
                </VirtualTableColumn>
                <VirtualTableColumn semantic="duration" label="延迟" width="100">
                  <template #default="{ row: s }">{{ tools.formatLatency(s.avgLatencyMs) }}</template>
                </VirtualTableColumn>
                <VirtualTableColumn semantic="count" label="请求数" width="100">
                  <template #default="{ row: s }">{{ tools.formatNumber(s.requests) }}</template>
                </VirtualTableColumn>
                <VirtualTableColumn label="熔断" width="100">
                  <template #default="{ row: s }">
                    <span :class="tag({ type: tools.CircuitStateMap[s.circuitState]?.type })">{{ tools.CircuitStateMap[s.circuitState]?.label }}</span>
                  </template>
                </VirtualTableColumn>
              </VirtualTable>
              <div v-else class="text-t-muted">暂无 context 统计数据</div>
              <!-- ClickHouse 历史统计 -->
              <div class="mt-4 border-t pt-3">
                <div class="flex items-center justify-between mb-2">
                  <div class="font-medium text-sm">历史统计 (ClickHouse)</div>
                  <el-radio-group v-model="row._chTimeRange" @change="loadContextHistory(row)">
                    <el-radio-button value="1h">1小时</el-radio-button>
                    <el-radio-button value="24h">24小时</el-radio-button>
                    <el-radio-button value="7d">7天</el-radio-button>
                  </el-radio-group>
                </div>
                <el-alert v-if="row._chUnavailable" type="warning" :closable="false" title="历史统计暂不可用（ClickHouse）" />
                <VirtualTable v-else-if="row._contextHistory" :data="row._contextHistory" border v-loading="row._chLoading" max-height="min(400px, 50dvh)">
                  <VirtualTableColumn prop="context_key" label="Context" width="120"  show-overflow-tooltip/>
                  <VirtualTableColumn semantic="count" label="请求数" width="100">
                    <template #default="{ row: s }">{{ tools.formatNumber(Number(s.requests)) }}</template>
                  </VirtualTableColumn>
                  <VirtualTableColumn semantic="rate" label="成功率" width="100">
                    <template #default="{ row: s }">{{ (Number(s.success_rate) * 100).toFixed(1) }}%</template>
                  </VirtualTableColumn>
                  <VirtualTableColumn semantic="duration" label="平均延迟" width="100">
                    <template #default="{ row: s }">{{ tools.formatLatency(Math.round(Number(s.avg_latency))) }}</template>
                  </VirtualTableColumn>
                  <VirtualTableColumn label="错误数" width="100">
                    <template #default="{ row: s }">{{ Number(s.errors) }}</template>
                  </VirtualTableColumn>
                </VirtualTable>
                <!-- 展开区按钮同样走纯 HTML + 委托：expand 内容是懒建但展开后照样每行一份 -->
                <div v-else @click="onActionClick($event, row)">
                  <button type="button" :class="btn({ loading: row._chLoading })" data-act="loadContextHistory">加载历史</button>
                </div>
              </div>
            </div>
            <div v-else class="text-t-muted" @click="onActionClick($event, row)">
              <button type="button" :class="btn({ loading: row._contextLoading })" data-act="loadContextStats">加载统计</button>
            </div>
          </div>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="ID" :width="TBL_EXPAND_ID_WIDTH" align="center" :class-name="TBL_EXPAND_ID_CLASS" :label-class-name="TBL_EXPAND_ID_CLASS">
        <template #default="{ row }">
          <TableExpandId :id="row.id" :expanded="isRowExpanded(row.id)" @toggle="toggleRowExpand(row)" />
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="name" label="名称" min-width="120">
        <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.name)">{{ row.name }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="url" label="URL" min-width="200">
        <template #default="{ row }"><span class="cursor-pointer font-mono text-sm" @click="copy(row.url)">{{ row.url }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn label="等级" width="80">
        <template #default="{ row }">
          <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
          <span :class="tag({ type: tools.TierMap[row.tier]?.type })">{{ tools.TierMap[row.tier]?.label ?? 'T' + row.tier }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="权重" width="70">
        <template #default="{ row }">{{ row.baseWeight ?? 30 }}</template>
      </VirtualTableColumn>
      <VirtualTableColumn label="分组" width="150">
        <template #default="{ row }">
          <span v-for="gid in (store.proxyGroupsMap.get(row.id) || [])" :key="gid" :class="tag()" class="mr-1">{{ store.groupsMap.get(gid)?.name }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="状态" width="80">
        <template #default="{ row }">
          <el-switch v-if="row.status !== 3 && hasPermiOr(['biz:proxy:edit'])"
            :model-value="row.status === 1"
            :loading="row._statusLoading"
            @change="(val) => handleToggleStatus(row, val)" />
          <span v-else-if="row.status !== 3" :class="tag({ type: row.status === 1 ? 'success' : 'info' })">{{ row.status === 1 ? '启用' : '禁用' }}</span>
          <span v-else :class="tag({ type: 'danger' })">故障</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="健康" width="80">
        <template #default="{ row }">
          <span :class="tag({ type: row.isHealthy === 1 ? 'success' : 'danger' })">{{ row.isHealthy === 1 ? '健康' : '异常' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn semantic="duration" label="延迟" width="80">
        <template #default="{ row }">{{ tools.formatLatency(row.avgLatencyMs) }}</template>
      </VirtualTableColumn>
      <VirtualTableColumn semantic="count" label="请求数" width="100">
        <template #default="{ row }">{{ tools.formatNumber(row.totalRequests) }}</template>
      </VirtualTableColumn>
      <VirtualTableColumn semantic="rate" label="成功率" width="80">
        <template #default="{ row }">{{ tools.formatSuccessRate(row.totalRequests, row.successRequests) }}</template>
      </VirtualTableColumn>
      <!-- 操作列用纯 HTML button + 整格委托 [人工决策-2026-08-08 12:54:53]
           el-button 单个约 12+ 响应式单元(useDeprecated 的 watch + 3 次 inject + useFormSize/useFormItem
           + 8 个 computed + useButtonCustomStyle)；渲染出来就是 <button class="el-button">，纯 HTML 挂同名
           class 视觉逐像素一致(含 .el-button+.el-button 的 12px 间距)但 0 组件实例。
           btn() 尺寸档位从 appStore.size 派生禁写死，否则导航栏尺寸开关对本列失效。
           权限门禁 v-if="hasPermiOr([...])" 原样保留 —— 委托只改「怎么触发」，不碰「能不能看见」。
           机制见 libs/table_popper.js 头注释 -->
      <VirtualTableColumn align="left" class-name="table-action-cell" label="操作" width="320" :fixed="isMobile ? false : 'right'">
        <template #default="{ row }">
          <div class="table-actions table-action-row" @click="onActionClick($event, row)">
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit">编辑</button>
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, loading: row._checking })" data-act="check">检查</button>
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'warning' })" data-act="qualityCheck">质量检测</button>
              <button type="button" :class="btn({ link: true, type: 'primary' })" data-act="stats">统计</button>
              <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'success' })" data-act="stress">压测</button>
              <button type="button" :class="btn({ link: true })" data-act="healthHistory">健康历史</button>
              <button v-if="row.status === 3 && hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'success' })" data-act="recover">恢复</button>
              <button v-if="hasPermiOr(['biz:proxy:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete">删除</button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 批量导入弹窗 -->
    <el-dialog v-model="importDialogVisible" title="批量导入代理" :width="isMobile ? '95%' : '700px'" :show-close="!importBusy" :close-on-click-modal="false" :close-on-press-escape="!importBusy" @close="endImportSession">
      <el-form :disabled="importBusy" label-width="auto">
        <el-form-item label="代理列表">
          <el-input v-model="importText" type="textarea" :rows="10" placeholder="每行一个代理 URL" />
          <div class="text-sm text-t-muted mt-2">
            支持格式（点击复制）：
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt" @click="copy('http://host:port')">http://host:port</code>
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt ml-2" @click="copy('socks5://user:pass@host:port')">socks5://user:pass@host:port</code>
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt ml-2" @click="copy('socks5+tls://user:pass@host:port')">socks5+tls://user:pass@host:port</code>
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt ml-2" @click="copy('http://user:pass@host:port')">http://user:pass@host:port</code>
          </div>
        </el-form-item>
        <el-form-item v-if="hasPermiOr(['biz:proxy:edit'])" label="分组">
          <el-select v-model="importGroupIds" multiple filterable placeholder="搜索并选择分组" style="width: 100%">
            <el-option v-for="g in store.groups" :key="g.id" :label="g.name" :value="g.id" />
          </el-select>
        </el-form-item>
      </el-form>
      <div v-if="parsedProxies.length" class="mt-4">
        <div class="mb-2 flex justify-between items-center">
          <span class="text-sm">解析结果：{{ parsedProxies.length }} 个代理，健康 {{ healthyCount }} 个</span>
          <span class="text-sm text-t-muted">已选 {{ selectedImportRows.length }} 个</span>
          <el-button type="primary" @click="handleBatchCheck" :loading="batchChecking" :disabled="!parsedProxies.length || importSubmitting" v-if="hasPermiOr(['biz:proxy:edit'])">一键检查</el-button>
        </div>
        <VirtualTable :data="parsedProxies" max-height="min(300px, 50dvh)" border @selection-change="handleImportSelectionChange" ref="importTableRef">
          <VirtualTableColumn type="selection" width="40" />
          <VirtualTableColumn prop="name" label="名称" width="150" />
          <VirtualTableColumn prop="url" label="URL" show-overflow-tooltip />
          <VirtualTableColumn label="健康" width="100">
            <template #default="{ row }">
              <span v-if="row._healthy === true" :class="tag({ type: 'success' })">健康 {{ row._latencyMs }}ms</span>
              <span v-else-if="row._healthy === false" :class="tag({ type: 'danger' })">异常</span>
              <span v-else class="text-t-muted text-sm">未检查</span>
            </template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
      <template #footer>
        <el-button :disabled="importSubmitting" @click="importDialogVisible = false">取消</el-button>
        <el-button type="info" :disabled="importBusy" @click="parseImportText">解析预览</el-button>
        <el-button type="success" @click="selectHealthyProxies" :disabled="healthyCount === 0 || importBusy">选择健康</el-button>
        <el-button type="primary" @click="handleImportSubmit" :disabled="batchChecking || !selectedImportRows.length" :loading="importSubmitting">导入选中 ({{ selectedImportRows.length }})</el-button>
      </template>
    </el-dialog>

    <!-- 编辑弹窗 -->
    <el-dialog v-model="dialogVisible" destroy-on-close :show-close="!submitting" :close-on-click-modal="false" :close-on-press-escape="!submitting" :title="editingId ? '编辑代理' : '新增代理'" :width="isMobile ? '95%' : '680px'">
      <el-form :disabled="submitting" :inert="submitting" v-config-diff="formDiff" :model="form" label-width="auto">
        <el-form-item label="名称" required>
          <el-input v-model="form.name" placeholder="代理名称" />
        </el-form-item>
        <el-form-item label="URL" required>
          <el-input v-model="form.url" placeholder="http://host:port" />
          <div class="text-sm text-t-muted mt-1">
            支持格式（点击复制）：
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt" @click="copy('http://host:port')">http://host:port</code>
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt ml-2" @click="copy('socks5://user:pass@host:port')">socks5://user:pass@host:port</code>
            <code class="bg-t-surface-alt px-1 cursor-pointer hover:bg-t-surface-alt ml-2" @click="copy('socks5+tls://user:pass@host:port')">socks5+tls://user:pass@host:port</code>
          </div>
        </el-form-item>
        <el-form-item label="状态" data-config-key="status">
          <el-select v-model="form.status" style="width: 100%">
            <el-option label="启用" :value="1" />
            <el-option label="禁用" :value="2" />
          </el-select>
        </el-form-item>
        <el-form-item label="等级" data-config-key="tier">
          <el-select v-model="form.tier" style="width: 100%">
            <el-option label="金牌 (Tier 1)" :value="1" />
            <el-option label="银牌 (Tier 2)" :value="2" />
            <el-option label="铜牌 (Tier 3)" :value="3" />
          </el-select>
        </el-form-item>
        <el-form-item label="基础权重" data-config-key="baseWeight">
          <el-input-number v-model="form.baseWeight" :min="0" :max="100" />
          <div class="text-sm text-t-muted mt-1">0-100，金牌建议 100，银牌 60，铜牌 30</div>
        </el-form-item>
        <el-form-item v-if="hasPermiOr(['biz:proxy:edit'])" label="分组" data-config-key="groupIds">
          <el-select v-model="form.groupIds" multiple filterable placeholder="搜索并选择分组" style="width: 100%">
            <el-option v-for="g in store.groups" :key="g.id" :label="g.name" :value="g.id" />
          </el-select>
        </el-form-item>
        <el-form-item label="备注">
          <el-input v-model="form.remark" type="textarea" :rows="2" />
        </el-form-item>
        <el-divider content-position="left">
          <span>到期回退</span>
          <span v-if="formDiff.sectionCount('fallback') > 0" class="config-diff-badge ml-1.5">{{ formDiff.sectionCount('fallback') }}</span>
        </el-divider>
        <el-form-item label="到期时间" data-config-key="expiresAt">
          <el-date-picker v-model="form.expiresAt" type="datetime" placeholder="留空=永不过期" value-format="YYYY-MM-DD HH:mm:ss" style="width: 100%" />
          <div class="text-sm text-t-muted mt-1">业务时区时间，到期后按下方回退模式处理绑定该代理的账号</div>
        </el-form-item>
        <el-form-item label="回退模式" data-config-key="fallbackMode">
          <el-select v-model="form.fallbackMode" style="width: 100%">
            <el-option label="不回退 (none)" value="none" />
            <el-option label="直连 (direct)" value="direct" />
            <el-option label="切备用代理 (proxy)" value="proxy" />
          </el-select>
        </el-form-item>
        <el-form-item v-if="form.fallbackMode === 'proxy'" label="备用代理" data-config-key="backupProxyId">
          <el-select v-model="form.backupProxyId" placeholder="选择备用代理" clearable filterable style="width: 100%">
            <el-option v-for="p in backupProxyOptions" :key="p.id" :label="`${p.name} (${p.url})`" :value="p.id" />
          </el-select>
        </el-form-item>
        <el-form-item label="预警天数" data-config-key="expiryWarnDays">
          <el-input-number v-model="form.expiryWarnDays" :min="0" controls-position="right" />
          <span class="text-sm text-t-muted ml-2">到期前几天纳入预警，0=不预警</span>
        </el-form-item>
      </el-form>
      <div class="mt-4">
        <div class="text-sm font-medium text-t-secondary mb-2">传输配置（覆盖分组和全局默认）</div>
        <div v-if="form.groupIds?.length > 1" class="text-sm text-t-muted mb-2">多分组代理：实际生效的分组配置取决于请求路由的分组，此处展示第一个分组的继承值作为参考</div>
        <TransportConfigForm ref="transportEditor" :saving="submitting" v-model="form.transportConfig" :inherited="proxyInheritedConfig" />
      </div>
      <template #footer>
        <el-button text type="info" @click="resetProxyForm" class="!float-left">重置为默认</el-button>
        <el-button :disabled="submitting" @click="dialogVisible = false">取消</el-button>
        <el-button type="primary" plain @click="handleSubmit(false)" :loading="submitting">保存</el-button>
        <el-button type="primary" @click="handleSubmit(true)" :loading="submitting">保存并且关闭</el-button>
      </template>
    </el-dialog>

    <!-- 健康检查历史弹窗 -->
    <el-dialog v-model="healthHistoryVisible" :width="isMobile ? '95%' : '700px'" destroy-on-close>
      <template #header>
        <div class="flex flex-wrap items-center justify-between gap-2">
          <span>健康检查历史 - {{ healthHistoryProxyName }}</span>
          <el-button v-if="healthHistoryList.length && hasPermiOr(['biz:proxy:remove'])" type="danger" plain @click="handleClearHealthHistory">清除历史</el-button>
        </div>
      </template>
      <div>
        <div v-if="healthHistoryLoading" class="text-center py-8">
          <el-icon class="is-loading text-2xl"><Refresh /></el-icon>
        </div>
        <div v-else-if="healthHistoryLoadError" class="text-center py-8 text-red-400">加载失败</div>
        <div v-else-if="!healthHistoryList.length" class="text-center py-8 text-t-muted">暂无检查记录</div>
        <el-timeline v-else>
          <el-timeline-item v-for="(item, idx) in healthHistoryList" :key="idx" :timestamp="formatTime(item.time)" placement="top" :type="item.healthy ? 'success' : 'danger'">
            <div class="flex items-center gap-2">
              <el-tag :type="item.healthy ? 'success' : 'danger'">{{ item.healthy ? '健康' : '异常' }}</el-tag>
              <span v-if="item.latencyMs" class="text-sm text-t-secondary">{{ item.latencyMs }}ms</span>
              <el-tag v-if="item.statusCode" type="info">{{ item.statusCode }}</el-tag>
            </div>
            <div v-if="item.error" class="text-sm text-red-500 mt-1">{{ item.error }}</div>
            <div v-if="item.request" class="text-sm text-t-muted mt-1">{{ item.request.method }} {{ item.request.url }} via {{ item.request.proxy }}</div>
          </el-timeline-item>
        </el-timeline>
      </div>
    </el-dialog>

    <!-- 质量检测报告弹窗 -->
    <el-dialog v-model="qualityDialogVisible" :title="`质量检测报告 - ${qualityProxyName}`" :width="isMobile ? '95%' : '700px'" destroy-on-close>
      <div v-if="qualityLoading" class="text-center py-12">
        <el-icon class="is-loading text-3xl"><Refresh /></el-icon>
        <div class="text-t-muted mt-3">正在检测中，请稍候...</div>
      </div>
      <div v-else-if="qualityError" class="text-center py-12">
        <div class="text-red-400 text-lg">检测失败</div>
        <div class="text-t-muted mt-2">{{ qualityError }}</div>
      </div>
      <div v-else-if="qualityResult">
        <!-- 头部信息卡片 -->
        <div class="flex items-center justify-between p-4 bg-t-surface-alt rounded-lg mb-4">
          <div>
            <div class="text-lg font-bold">{{ qualityResult.summary }}</div>
            <div class="text-sm text-t-secondary mt-1">
              <span v-if="qualityResult.exitIp" class="cursor-pointer" @click="copy(qualityResult.exitIp)" title="点击复制">出口 IP: {{ qualityResult.exitIp }}</span>
              <span v-if="qualityResult.exitRegion" class="ml-3 cursor-pointer" @click="copy(qualityResult.exitRegion)" title="点击复制">地区: {{ qualityResult.exitRegion }}</span>
              <span v-if="qualityResult.baseLatencyMs" class="ml-3">基础延迟: {{ qualityResult.baseLatencyMs }}ms</span>
            </div>
            <div class="text-sm text-t-muted mt-1">检测时间: {{ formatTime(qualityResult.checkedAt) }}</div>
          </div>
          <div class="text-center">
            <div class="text-4xl font-bold" :class="gradeColorClass">{{ qualityResult.grade }}</div>
            <div class="text-lg text-t-secondary">{{ qualityResult.score }} 分</div>
          </div>
        </div>
        <!-- 检测项表格 -->
        <VirtualTable :data="qualityResult.items" border max-height="min(400px, 50dvh)">
          <VirtualTableColumn prop="target" label="检测项" width="160">
            <template #default="{ row }">{{ qualityTargetLabels[row.target] }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="状态" width="100">
            <template #default="{ row }">
              <span :class="tag({ type: qualityStatusType[row.status] })">{{ qualityStatusLabel[row.status] }}</span>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn label="HTTP" width="80">
            <template #default="{ row }">
              <span v-if="row.httpStatus">{{ row.httpStatus }}</span>
              <span v-else class="text-t-muted">-</span>
            </template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="duration" label="延迟" width="100">
            <template #default="{ row }">{{ row.latencyMs }}ms</template>
          </VirtualTableColumn>
          <VirtualTableColumn prop="message" label="说明" show-overflow-tooltip />
        </VirtualTable>
      </div>
    </el-dialog>

    <!-- 压测弹窗 -->
    <StressTestDialog v-model="stressDialogVisible" :proxy-id="stressProxyId" :proxy-name="stressProxyName" />

    <!-- 单代理统计弹窗 -->
    <el-dialog v-model="statsDialogVisible" :title="`代理统计 - ${statsProxyName}`" width="min(900px, 95vw)" destroy-on-close>
      <div class="mb-4 flex items-center gap-2">
        <span class="text-sm text-t-secondary">时间范围:</span>
        <el-radio-group v-model="statsTimeRange" @change="loadProxyStats">
          <el-radio-button value="1h">1小时</el-radio-button>
          <el-radio-button value="6h">6小时</el-radio-button>
          <el-radio-button value="24h">24小时</el-radio-button>
          <el-radio-button value="7d">7天</el-radio-button>
        </el-radio-group>
        <el-button :icon="Refresh" :loading="statsLoading" @click="loadProxyStats">刷新</el-button>
      </div>
      <!-- 统计不可用提示（ClickHouse 不可用等）：避免空图表伪装成无数据 -->
      <el-alert
        v-if="statsUnavailable"
        title="统计暂不可用（ClickHouse）"
        description="延迟趋势与 Context 历史数据当前无法获取，请稍后重试"
        type="warning"
        show-icon
        :closable="false"
      />
      <template v-else>
      <!-- 延迟趋势 -->
      <div class="bg-t-surface border rounded-lg p-4 mb-4">
        <h4 class="text-base font-medium mb-2">延迟趋势</h4>
        <div ref="proxyLatencyRef" class="h-64" />
      </div>
      <!-- 请求走势 -->
      <div class="bg-t-surface border rounded-lg p-4 mb-4">
        <h4 class="text-base font-medium mb-2">请求走势</h4>
        <div ref="proxyRequestsRef" class="h-48" />
      </div>
      <!-- Context 维度统计 -->
      <div class="bg-t-surface border rounded-lg p-4">
        <h4 class="text-base font-medium mb-2">Context 维度</h4>
        <VirtualTable :data="statsContextData" border v-loading="statsLoading" max-height="min(400px, 50dvh)">
          <VirtualTableColumn prop="context_key" label="Context" width="160">
            <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.context_key)" title="点击复制">{{ row.context_key }}</span></template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="count" label="请求数" width="100">
            <template #default="{ row }">{{ tools.formatNumber(Number(row.requests)) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="rate" label="成功率" width="100">
            <template #default="{ row }">{{ (Number(row.success_rate) * 100).toFixed(1) }}%</template>
          </VirtualTableColumn>
          <VirtualTableColumn semantic="duration" label="平均延迟" width="100">
            <template #default="{ row }">{{ tools.formatLatency(Math.round(Number(row.avg_latency))) }}</template>
          </VirtualTableColumn>
          <VirtualTableColumn label="错误数" width="100">
            <template #default="{ row }">{{ Number(row.errors) }}</template>
          </VirtualTableColumn>
        </VirtualTable>
      </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup>
import { ref, computed, nextTick, onBeforeUnmount, watch } from 'vue'
import { Refresh, Search } from '@element-plus/icons-vue'
import { ElMessage, ElMessageBox } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { echarts, chartDarkMode, getChartColors } from '@/shared/libs/echarts.js'
import { formatDateTime, formatDateTimeShort } from '@/shared/libs/lib.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTableExpand, TBL_SELECTION_WIDTH, TBL_EXPAND_ID_WIDTH, TBL_EXPAND_HIDDEN_CLASS, TBL_EXPAND_ID_CLASS } from '@/admin/libs/table_expand.js'
import TableExpandId from '@/admin/components/TableExpandId/index.vue'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import * as httpApis from '../http_api.js'
import { useProxyPoolStore } from '../store.js'
import * as tools from '../tools.js'
import { copy } from '../tools.js'
import TransportConfigForm from './transport_config_form.vue'
import StressTestDialog from './stress_test_dialog.vue'

const store = useProxyPoolStore()
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const tableRef = ref(null)
const { expandedRows, isRowExpanded, handleExpandChange, toggleRowExpand } = useTableExpand(tableRef)
const tableMaxHeight = useTableMaxHeight(tableRef)

// 操作列纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
// 本表没有 data-tip（无 el-tooltip 可收），故不取 tipDelegate；将来加提示时再接
const { btn, tag, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => openDialog(row),
  check: (row) => handleCheckOne(row),
  qualityCheck: (row) => handleQualityCheck(row),
  stats: (row) => openStatsDialog(row),
  stress: (row) => openStressDialog(row),
  healthHistory: (row) => showHealthHistory(row),
  recover: (row) => handleRecoverProxy(row),
  // 展开区（Per-Context 统计）的两个加载动作，与操作列共用同一张动作表
  loadContextStats: (row) => loadContextStats(row),
  loadContextHistory: (row) => loadContextHistory(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, '确定删除？', () => handleDelete(row.id), { width: 150, confirmButtonType: 'danger' }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const selectedRows = ref([])
const checkingAll = ref(false)

// 筛选
const keyword = ref('')
const filterGroup = ref('')
const filterStatus = ref('')
const filterHealth = ref('')

const filteredList = computed(() => {
  return store.proxies.filter(p => {
    if (keyword.value && !p.name.includes(keyword.value) && !p.url.includes(keyword.value)) return false
    if (filterGroup.value && !(store.proxyGroupsMap.get(p.id) || []).includes(filterGroup.value)) return false
    if (filterStatus.value !== '' && p.status !== filterStatus.value) return false
    if (filterHealth.value !== '' && p.isHealthy !== filterHealth.value) return false
    return true
  })
})

// 行集合变化后清共用弹层的行内锚点：本表数据是 store 派生的 computed（没有本地 list.value = 赋值点），
// 故靠 watch 行数/首尾 id 变化来兜。锚点是行内 DOM，行被卸载后成游离节点，
// 弹层会留在原地或跳到左上角（tooltip 单实例的固有约束，见 libs/table_popper.js）
watch(() => filteredList.value.map(p => p.id).join(','), () => {
  resetTooltip()
  resetConfirm()
})

// 弹窗
const dialogVisible = ref(false)
const editingId = ref(null)
const submitting = ref(false)
const transportEditor = ref(null)
const defaultProxyForm = () => ({ name: '', url: '', status: 1, remark: '', groupIds: [], tier: 3, baseWeight: 30, transportConfig: {}, expiresAt: null, fallbackMode: 'none', backupProxyId: null, expiryWarnDays: 0 })
const form = ref(defaultProxyForm())
const formDiff = useConfigDiff(form, defaultProxyForm, {
  saving: submitting,
  ignore: ['id', 'name', 'url', 'remark', 'transportConfig'],
  sections: {
    fallback: ['expiresAt', 'fallbackMode', 'backupProxyId', 'expiryWarnDays'],
  },
  enabled: () => dialogVisible.value,
  skipWhen: (path, cur) => path === 'backupProxyId' && cur?.fallbackMode !== 'proxy',
})
// 备用代理候选：排除自身，避免回退到自己
const backupProxyOptions = computed(() => store.proxies.filter(p => p.id !== editingId.value))
// 代理编辑时的继承配置 = 全局 + 第一个有配置的分组
const proxyInheritedConfig = computed(() => {
  const globalConf = store.transportConfig || {}
  const groupIds = form.value.groupIds || []
  for (const gid of groupIds) {
    const group = store.groupsMap.get(gid)
    if (group?.transportConfig && Object.keys(group.transportConfig).length) {
      return { ...globalConf, ...group.transportConfig }
    }
  }
  return globalConf
})

// 批量导入
const importDialogVisible = ref(false)
const importText = ref('')
const importGroupIds = ref([])
const parsedProxies = ref([])
const importSubmitting = ref(false)
const batchChecking = ref(false)
const importBusy = computed(() => batchChecking.value || importSubmitting.value)
const selectedImportRows = ref([])
const importTableRef = ref(null)

const healthyCount = computed(() => parsedProxies.value.filter(p => p._healthy === true).length)

let importSession = 0

const endImportSession = () => {
  importSession++
  batchChecking.value = false
}

const openImportDialog = () => {
  if (importSubmitting.value) return
  endImportSession()
  importText.value = ''
  importGroupIds.value = []
  parsedProxies.value = []
  selectedImportRows.value = []
  importDialogVisible.value = true
}

const parseImportText = () => {
  if (importBusy.value) return
  const allLines = importText.value.split('\n')
  parsedProxies.value = []
  // 后端接受集合（与 proxy_pool.service.ts / proxy_pool_utils ALLOWED_PROTOCOLS 一致）：http/https/socks5/socks5h/socks5+tls
  const accepted = /^(https?|socks5(h|\+tls)?):\/\//i
  const hasScheme = /^[a-z][a-z0-9+.-]*:\/\//i
  const invalidLines = []
  allLines.forEach((line, i) => {
    const trimmed = line.trim()
    if (!trimmed) return
    let url = trimmed
    if (hasScheme.test(url)) {
      // 已带协议前缀：必须在后端接受集合内，否则前端直接判非法（不补 http:// 拼出垃圾 URL，闭合前后端合同）
      if (!accepted.test(url)) { invalidLines.push(i + 1); return }
    } else {
      // 无协议前缀的裸 host:port → 默认 http
      url = 'http://' + url
    }
    const match = url.match(/@?([^:@/]+):\d+$/)
    const host = match ? match[1] : `proxy-${parsedProxies.value.length + 1}`
    parsedProxies.value.push({ name: host, url, _healthy: undefined, _latencyMs: 0, _lineNum: i + 1 })
  })
  selectedImportRows.value = []
  if (invalidLines.length) ElMessage.warning(`已跳过 ${invalidLines.length} 行非法协议（仅支持 http/https/socks5/socks5h/socks5+tls）：行 ${invalidLines.join(', ')}`)
  if (!parsedProxies.value.length) ElMessage.warning('未解析到有效代理')
}

const handleBatchCheck = async () => {
  if (importBusy.value || !parsedProxies.value.length) return
  const session = importSession
  batchChecking.value = true
  const urls = parsedProxies.value.map(p => p.url)
  if (urls.length > 100) {
    ElMessage.warning('单次最多检查 100 个，超出部分将被忽略')
  }
  try {
    const res = await httpApis.batchCheckProxyUrlsApi(urls.slice(0, 100))
    if (session !== importSession || !importDialogVisible.value) return
    if (res.data?.results) {
      const resultMap = new Map(res.data.results.map(r => [r.url, r]))
      for (const p of parsedProxies.value) {
        const r = resultMap.get(p.url)
        if (r) {
          p._healthy = r.healthy
          p._latencyMs = r.latencyMs
        }
      }
      const { checked, total, truncated } = res.data
      const msg = truncated
        ? `检查 ${checked}/${total} 个，健康 ${healthyCount.value} 个`
        : `检查完成：健康 ${healthyCount.value} 个`
      ElMessage.success(msg)
    } else {
      for (const p of parsedProxies.value) {
        p._healthy = undefined
        p._latencyMs = 0
      }
      if (res.code === 200) ElMessage.error('检查失败，请重试')
    }
  } finally {
    if (session === importSession) batchChecking.value = false
  }
}

const handleImportSelectionChange = (rows) => {
  selectedImportRows.value = rows
}

const selectHealthyProxies = () => {
  const healthy = parsedProxies.value.filter(p => p._healthy === true)
  importTableRef.value?.clearSelection()
  healthy.forEach(row => importTableRef.value?.toggleRowSelection(row, true))
}

const handleImportSubmit = async () => {
  if (importBusy.value) return
  if (!selectedImportRows.value.length) { ElMessage.warning('请选择要导入的代理'); return }
  const seq = importSession
  const targetGroupIds = [...importGroupIds.value]
  // 记录原始行号用于错误提示
  const lineNumMap = selectedImportRows.value.map(p => p._lineNum)
  const items = selectedImportRows.value.map(p => ({ name: p.name, url: p.url }))
  importSubmitting.value = true
  try {
    const res = await httpApis.batchCreateProxiesApi(items)
    if (res.code !== 200) return
    if (res.data?.errors?.length) {
      const errMsg = res.data.errors.map(e => `第${lineNumMap[e.index]}行: ${e.reason}`).join('\n')
      ElMessageBox.alert(errMsg, `导入结果：成功 ${res.data.created} 个，失败 ${res.data.failed} 个`, { type: 'warning' })
    } else {
      ElMessage.success(res.data?.message)
    }
    // 为新创建的代理串行设置分组（后端有全局分组写锁，不能并发）
    // setProxyGroups=edit 权限守卫：无 edit 权限不发该请求（分组字段已隐藏），消除半成功
    if (targetGroupIds.length && res.data?.createdIds?.length && hasPermiOr(['biz:proxy:edit'])) {
      const failedIds = []
      for (const id of res.data.createdIds) {
        const groupRes = await httpApis.setProxyGroupsApi(id, targetGroupIds)
        if (groupRes.code !== 200) failedIds.push(id)
      }
      if (failedIds.length) {
        ElMessage.warning(`${res.data.createdIds.length - failedIds.length} 个代理分组设置成功，${failedIds.length} 个失败，请手动检查`)
      }
    }
    store.refreshInit()
    if (seq === importSession) {
      importDialogVisible.value = false
    }
  } finally {
    importSubmitting.value = false
  }
}

const resetProxyForm = () => {
  const f = form.value
  f.status = 1
  f.tier = 3
  f.baseWeight = 30
  f.transportConfig = {}
  f.expiresAt = null
  f.fallbackMode = 'none'
  f.backupProxyId = null
  f.expiryWarnDays = 0
  ElMessage.success('已重置为默认')
}

const openDialog = (row) => {
  if (row) {
    editingId.value = row.id
    const groupIds = [...(store.proxyGroupsMap.get(row.id) || [])]
    // expiresAt 后端为 UTC ISO，转业务时区时间字符串供 date-picker（提交时后端再转回 UTC）
    const expiresAt = row.expiresAt ? formatDateTime(row.expiresAt) : null
    form.value = { name: row.name, url: row.url, status: row.status, remark: row.remark || '', groupIds, tier: row.tier ?? 3, baseWeight: row.baseWeight ?? 30, transportConfig: row.transportConfig ? { ...row.transportConfig } : {}, expiresAt, fallbackMode: row.fallbackMode ?? 'none', backupProxyId: row.backupProxyId ?? null, expiryWarnDays: row.expiryWarnDays ?? 0 }
  } else {
    editingId.value = null
    form.value = defaultProxyForm()
  }
  dialogVisible.value = true
}

// closeAfter=true 保存后关弹窗；false 只保存、留在弹窗继续改（新建成功后切成编辑态）
const handleSubmit = async (closeAfter = true) => {
  if (submitting.value) return
  if (!form.value.name?.trim()) { ElMessage.error('请填写名称'); return }
  if (!form.value.url?.trim()) { ElMessage.error('请填写 URL'); return }

  submitting.value = true
  try {
    const { groupIds, ...data } = form.value
    // 非「切备用代理」模式清掉备用代理，避免残留无效引用
    if (data.fallbackMode !== 'proxy') data.backupProxyId = null
    let proxyId = editingId.value
    let ok = true
    if (editingId.value) {
      const res = await httpApis.updateProxyApi(editingId.value, data)
      if (res?.code !== 200) ok = false
    } else {
      const res = await httpApis.createProxyApi(data)
      if (res?.code !== 200) ok = false
      proxyId = res.data?.id
      if (proxyId) editingId.value = proxyId
    }
    if (!ok) return
    // setProxyGroups=edit 权限：无 edit 权限不发该请求（分组字段也已隐藏），消除半成功
    let groupOk = true
    if (proxyId && hasPermiOr(['biz:proxy:edit'])) {
      const groupRes = await httpApis.setProxyGroupsApi(proxyId, groupIds)
      if (groupRes.code !== 200) groupOk = false
    }
    transportEditor.value?.markSaved()
    if (groupOk) {
      formDiff.markSaved()
      ElMessage.success('保存成功')
    } else {
      ElMessage.warning('代理已保存，但分组设置失败')
    }
    store.refreshInit()
    if (closeAfter && groupOk) dialogVisible.value = false
  } finally {
    submitting.value = false
  }
}

const handleDelete = async (id) => {
  const res = await httpApis.deleteProxyApi(id)
  if (res.code !== 200) return
  ElMessage.success('删除成功')
  store.removeProxy(id)
}

const handleBatchDelete = async () => {
  const ids = selectedRows.value.map(r => r.id)
  const res = await httpApis.batchDeleteProxiesApi(ids)
  if (res.code !== 200) return
  ElMessage.success('删除成功')
  store.removeProxies(ids)
}

const handleSelectionChange = (rows) => {
  selectedRows.value = rows
}

const handleCheckOne = async (row) => {
  row._checking = true
  const res = await httpApis.checkProxyHealthApi(row.id)
  row._checking = false
  if (res.data) {
    row.isHealthy = res.data.healthy ? 1 : 0
    if (res.data.healthy) {
      ElMessage.success(`代理健康，延迟 ${res.data.latencyMs}ms`)
    } else {
      ElMessage.error(`代理异常${res.data.error ? `：${res.data.error}` : ''}`)
    }
  }
}

const handleCheckAll = async () => {
  checkingAll.value = true
  const res = await httpApis.checkAllProxiesHealthApi()
  checkingAll.value = false
  if (res.code !== 200) return
  if (res.data?.started === false) {
    ElMessage.warning(res.data.message)
    return
  }
  ElMessage.success('健康检查完成')
  store.refreshInit()
}

const handleQuery = () => store.refreshInit()

const handleReset = () => {
  keyword.value = ''
  filterGroup.value = ''
  filterStatus.value = ''
  filterHealth.value = ''
  store.refreshInit()
}

const formatTime = formatDateTime

const handleToggleStatus = async (row, val) => {
  row._statusLoading = true
  const newStatus = val ? 1 : 2
  const res = await httpApis.updateProxyApi(row.id, { status: newStatus })
  row._statusLoading = false
  if (res.code !== 200) return
  store.patchProxy(row.id, { status: newStatus })
}

const handleRecoverProxy = async (row) => {
  const res = await httpApis.updateProxyApi(row.id, { status: 1 })
  if (res.code !== 200) return
  ElMessage.success('代理已恢复')
  store.patchProxy(row.id, { status: 1 })
}

// 健康检查历史
const healthHistoryVisible = ref(false)
const healthHistoryLoading = ref(false)
const healthHistoryList = ref([])
const healthHistoryProxyName = ref('')
const healthHistoryProxyId = ref(null)

const healthHistoryLoadError = ref(false)

const showHealthHistory = async (row) => {
  healthHistoryProxyName.value = row.name
  healthHistoryProxyId.value = row.id
  healthHistoryVisible.value = true
  healthHistoryLoading.value = true
  healthHistoryLoadError.value = false
  healthHistoryList.value = []
  const res = await httpApis.getProxyHealthHistoryApi(row.id)
  healthHistoryLoading.value = false
  if (res.code === 200) {
    healthHistoryList.value = res.data ?? []
  } else {
    healthHistoryLoadError.value = true
  }
}

const handleClearHealthHistory = async () => {
  const res = await httpApis.clearProxyHealthHistoryApi(healthHistoryProxyId.value)
  if (res.code === 200) {
    healthHistoryList.value = []
    ElMessage.success('已清除')
  }
}

// 质量检测
const qualityDialogVisible = ref(false)
const qualityProxyName = ref('')
const qualityResult = ref(null)
const qualityLoading = ref(false)
const qualityError = ref('')
let qualitySeq = 0

const qualityTargetLabels = { base_connectivity: '基础连通性', openai: 'OpenAI', anthropic: 'Anthropic', gemini: 'Gemini', codex: 'Codex' }
const qualityStatusType = { pass: 'success', warn: 'warning', fail: 'danger' }
const qualityStatusLabel = { pass: '通过', warn: '告警', fail: '失败' }

const gradeColorClass = computed(() => {
  const g = qualityResult.value?.grade
  if (g === 'A') return 'text-green-500'
  if (g === 'B') return 'text-blue-500'
  if (g === 'C') return 'text-yellow-500'
  return 'text-red-500'
})

const handleQualityCheck = async (row) => {
  const seq = ++qualitySeq
  qualityProxyName.value = row.name
  qualityResult.value = null
  qualityError.value = ''
  qualityLoading.value = true
  qualityDialogVisible.value = true
  const res = await httpApis.checkProxyQualityApi(row.id)
  if (seq !== qualitySeq) return
  qualityLoading.value = false
  if (res.data) {
    qualityResult.value = res.data
  } else {
    qualityError.value = res.msg ?? '质量检测失败'
  }
}

// per-context 统计（API 返回 { workerId, stats }）
const loadContextStats = async (row) => {
  row._contextLoading = true
  const res = await httpApis.getProxyContextStatsApi(row.id)
  row._contextLoading = false
  if (res.code !== 200) {
    row._contextUnavailable = true
    row._contextWorkerId = ''
    row._contextStats = []
    return
  }
  row._contextUnavailable = false
  row._contextWorkerId = res.data?.workerId ?? ''
  row._contextStats = res.data?.stats ?? []
}

// ClickHouse 历史 context 统计
const loadContextHistory = async (row) => {
  if (!row._chTimeRange) row._chTimeRange = '1h'
  row._chLoading = true
  const res = await httpApis.getProxyContextHistoryApi(row.id, { timeRange: row._chTimeRange })
  row._chLoading = false
  // CH 不可用(503)显式置不可用，不用空数组伪装成"无历史"
  if (res.code !== 200) {
    row._chUnavailable = true
    row._contextHistory = []
    return
  }
  row._chUnavailable = false
  row._contextHistory = res.data ?? []
}

// ========== 单代理统计弹窗 ==========
const statsDialogVisible = ref(false)
const statsProxyName = ref('')
const statsProxyId = ref(0)
const statsTimeRange = ref('1h')
const statsLoading = ref(false)
const statsUnavailable = ref(false)
const statsContextData = ref([])
const proxyLatencyRef = ref(null)
const proxyRequestsRef = ref(null)
let proxyLatencyChart = null
let proxyRequestsChart = null

const formatMinuteLabel = (minute, timeRange) => {
  const local = formatDateTimeShort(minute)
  if (timeRange === '7d') return local.slice(5, 13)
  if (timeRange === '24h') return local.slice(5, 16)
  return local.slice(11, 16)
}

const openStatsDialog = async (row) => {
  statsProxyName.value = row.name
  statsProxyId.value = row.id
  statsTimeRange.value = '1h'
  statsUnavailable.value = false
  statsDialogVisible.value = true
  await nextTick()
  loadProxyStats()
}

const loadProxyStats = async () => {
  statsLoading.value = true
  const [trendRes, ctxRes] = await Promise.all([
    httpApis.getProxyLatencyTrendApi(statsProxyId.value, { timeRange: statsTimeRange.value }),
    httpApis.getProxyContextHistoryApi(statsProxyId.value, { timeRange: statsTimeRange.value }),
  ])
  statsLoading.value = false
  // 任一统计请求失败即视为不可用：不伪装空数据，显示不可用提示
  if (trendRes.code !== 200 || ctxRes.code !== 200) {
    statsUnavailable.value = true
    statsContextData.value = []
    // 图表区被 v-else 移除，销毁旧实例避免恢复后引用已脱离的 DOM
    proxyLatencyChart?.dispose(); proxyLatencyChart = null
    proxyRequestsChart?.dispose(); proxyRequestsChart = null
    return
  }
  statsUnavailable.value = false
  statsContextData.value = ctxRes.data ?? []
  await nextTick()
  renderProxyLatency(trendRes.data ?? [])
  renderProxyRequests(trendRes.data ?? [])
}

const renderProxyLatency = (data) => {
  if (!proxyLatencyRef.value) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!proxyLatencyChart) proxyLatencyChart = echarts.init(proxyLatencyRef.value)
  if (!data.length) { proxyLatencyChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, xAxis: { show: false }, yAxis: { show: false }, series: [] }, true); return }
  const times = data.map(d => formatMinuteLabel(d.minute, statsTimeRange.value))
  proxyLatencyChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['平均', 'P95', 'P99'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 50, right: 20, top: 35, bottom: 25 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: { type: 'value', name: 'ms', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
    series: [
      { name: '平均', type: 'line', data: data.map(d => Math.round(Number(d.avg_latency))), smooth: true, lineStyle: { width: 2 }, areaStyle: { opacity: 0.1 } },
      { name: 'P95', type: 'line', data: data.map(d => Math.round(Number(d.p95))), smooth: true, lineStyle: { width: 1, type: 'dashed' } },
      { name: 'P99', type: 'line', data: data.map(d => Math.round(Number(d.p99))), smooth: true, lineStyle: { width: 1, type: 'dotted' } },
    ],
  }, true)
}

const renderProxyRequests = (data) => {
  if (!proxyRequestsRef.value) return
  const { textColor, gridColor, tooltipBg, tooltipText } = getChartColors()
  if (!proxyRequestsChart) proxyRequestsChart = echarts.init(proxyRequestsRef.value)
  if (!data.length) { proxyRequestsChart.setOption({ title: { text: '暂无数据', left: 'center', top: 'center', textStyle: { color: textColor, fontSize: 14 } }, xAxis: { show: false }, yAxis: { show: false }, series: [] }, true); return }
  const times = data.map(d => formatMinuteLabel(d.minute, statsTimeRange.value))
  proxyRequestsChart.setOption({
    tooltip: { trigger: 'axis', backgroundColor: tooltipBg, textStyle: { color: tooltipText, fontSize: 14 } },
    legend: { data: ['请求数', '错误数'], textStyle: { color: textColor, fontSize: 14 }, top: 0 },
    grid: { left: 50, right: 20, top: 35, bottom: 25 },
    xAxis: { type: 'category', data: times, axisLabel: { color: textColor, fontSize: 14 }, axisLine: { lineStyle: { color: gridColor } } },
    yAxis: { type: 'value', axisLabel: { color: textColor, fontSize: 14 }, splitLine: { lineStyle: { color: gridColor } } },
    series: [
      { name: '请求数', type: 'bar', data: data.map(d => Number(d.requests)), itemStyle: { color: '#409eff' } },
      { name: '错误数', type: 'bar', data: data.map(d => Number(d.errors)), itemStyle: { color: '#f56c6c' } },
    ],
  }, true)
}

watch(statsDialogVisible, (val) => {
  if (!val) {
    proxyLatencyChart?.dispose(); proxyLatencyChart = null
    proxyRequestsChart?.dispose(); proxyRequestsChart = null
  }
})

watch(chartDarkMode, () => {
  if (!statsDialogVisible.value) return
  proxyLatencyChart?.dispose(); proxyLatencyChart = null
  proxyRequestsChart?.dispose(); proxyRequestsChart = null
  nextTick(loadProxyStats)
})

onBeforeUnmount(() => {
  endImportSession()
  proxyLatencyChart?.dispose()
  proxyRequestsChart?.dispose()
})

// ========== 压测 ==========
const stressDialogVisible = ref(false)
const stressProxyName = ref('')
const stressProxyId = ref(0)

const openStressDialog = (row) => {
  stressProxyName.value = row.name
  stressProxyId.value = row.id
  stressDialogVisible.value = true
}

</script>
