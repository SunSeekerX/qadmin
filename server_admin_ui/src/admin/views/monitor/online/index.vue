<template>
  <div class="app-container">
    <el-form :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="登录地址" prop="ipaddr">
        <el-input
          v-model="queryParams.ipaddr"
          placeholder="请输入登录地址"
          clearable
          style="width: calc(200px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item label="用户名称" prop="userName">
        <el-input
          v-model="queryParams.userName"
          placeholder="请输入用户名称"
          clearable
          style="width: calc(200px * var(--admin-field-scale))"
          @keyup.enter="handleQuery"
        />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>
    <pagination v-show="total > 0" :total="total" v-model:page="pageNum" v-model:limit="pageSize" storage-key="monitor:online" />
    <VirtualTable
      ref="tableRef"
      v-loading="loading"
      :data="onlineList.slice((pageNum - 1) * pageSize, pageNum * pageSize)"
      style="width: 100%"
      :height="tableMaxHeight"
    >
      <VirtualTableColumn label="序号" width="50" type="index" align="center">
        <template #default="scope">
          <span>{{ (pageNum - 1) * pageSize + scope.$index + 1 }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn width="180" label="会话编号" align="center" prop="tokenId" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="160" label="登录名称" align="center" prop="userName" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="140" label="所属部门" align="center" prop="deptName" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="180" label="主机" align="center" prop="ipaddr" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="140" label="登录地点" align="center" prop="loginLocation" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="140" label="操作系统" align="center" prop="os" :show-overflow-tooltip="true" />
      <VirtualTableColumn width="140" label="浏览器" align="center" prop="browser" :show-overflow-tooltip="true" />
      <VirtualTableColumn label="登录时间" align="center" prop="loginTime" width="210">
        <template #default="scope">
          <span>{{ formatDateTime(scope.row.loginTime) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="剩余有效期" align="center" prop="expireSec" width="120">
        <template #default="scope">
          <span>{{ formatRemain(scope.row.expireSec) }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="过期时间" align="center" prop="expireTime" width="210">
        <template #default="scope">
          <span>{{ scope.row.expireTime ? formatDateTime(scope.row.expireTime) : '-' }}</span>
        </template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn width="150" label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['monitor:online:forceLogout'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="forceLogout"><el-icon><Delete /></el-icon><span>强退</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>


    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Online">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { forceLogout, listOnline as initData } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  forceLogout: (row, el) => openConfirm(el, `是否确认强退名称为"${row.userName}"的用户?`, () => handleForceLogout(row), { width: 300 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const onlineList = ref([])
const loading = ref(true)
const total = ref(0)
const pageNum = ref(1)
const pageSize = ref(pagePref.initPageSize('monitor:online', 10))

const queryParams = ref({
  ipaddr: undefined,
  userName: undefined,
})

// 会话剩余有效期：-1=后端未设过期(理论不出现,写入侧恒带 TTL), 0=即将失效
const formatRemain = (sec) => {
  if (sec === undefined || sec === null || sec < 0) return '永久'
  if (sec === 0) return '即将失效'
  const d = Math.floor(sec / 86400)
  const h = Math.floor((sec % 86400) / 3600)
  const m = Math.floor((sec % 3600) / 60)
  if (d > 0) return `${d}天${h}小时`
  if (h > 0) return `${h}小时${m}分`
  return `${m}分`
}

/** 查询登录日志列表 */
const getList = async () => {
  loading.value = true
  const response = await initData(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetTooltip()
  resetConfirm()
  onlineList.value = response.data.rows
  total.value = response.data.total
}
/** 搜索按钮操作 */
function handleQuery() {
  pageNum.value = 1
  getList()
}
/** 重置按钮操作 */
function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}
/** 强退按钮操作 */
const handleForceLogout = async (row) => {
  const res = await forceLogout(row.tokenId)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
