<template>
  <div class="app-container">
    <div class="table-toolbar">
    <el-form v-filter-scope="{ manual: 'auto' }" :model="queryParams" ref="queryRef" :inline="true">
      <el-form-item label="配置名" prop="name">
        <el-input v-model="queryParams.name" placeholder="请输入配置名" clearable style="width: calc(220px * var(--admin-field-scale))" @keyup.enter="handleQuery" />
      </el-form-item>
      <el-form-item>
        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>
        <el-button icon="Refresh" @click="resetQuery">重置</el-button>
      </el-form-item>
    </el-form>

    <el-row :gutter="10" class="mb8">
      <el-col :span="1.5">
        <el-button type="primary" plain icon="Plus" @click="handleAdd" v-if="hasPermiOr(['infra:file-config:add'])">新增</el-button>
      </el-col>
      <right-toolbar @queryTable="getList"></right-toolbar>
    </el-row>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="infra:file_config"
      @pagination="getList"
    />
    <VirtualTable ref="tableRef" v-loading="loading" :data="configList" :height="tableMaxHeight">
      <VirtualTableColumn label="编号" align="center" prop="id" width="80"  show-overflow-tooltip/>
      <VirtualTableColumn label="配置名" align="center" prop="name" :show-overflow-tooltip="true" />
      <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
      <VirtualTableColumn label="存储类型" align="center" prop="storage" width="120" show-overflow-tooltip>
        <template #default="scope">
          <span :class="tag()">{{ storageLabels[scope.row.storage] || scope.row.storage }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="主配置" align="center" width="100">
        <template #default="scope">
          <span v-if="scope.row.master === '1'" :class="tag({ type: 'success' })">主</span>
          <div v-else @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['infra:file-config:edit'])" type="button" :class="btn({ type: 'primary' })" data-act="setMaster">设为主</button>
          </div>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="创建时间" align="center" prop="createTime" width="210" show-overflow-tooltip>
        <template #default="scope"><span>{{ formatDateTime(scope.row.createTime) }}</span></template>
      </VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="200">
        <template #default="scope">
          <div class="table-action-row" @click="onActionClick($event, scope.row)">
            <button v-if="hasPermiOr(['infra:file-config:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
            <button v-if="hasPermiOr(['infra:file-config:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />


    <el-dialog :title="title" v-model="open" :width="isMobile ? '95%' : '600px'" append-to-body :close-on-click-modal="false">
      <el-form ref="configRef" v-config-diff="formDiff" :model="form" :rules="rules" label-width="auto" :label-position="isMobile ? 'top' : 'right'">
        <el-form-item label="配置名" prop="name">
          <el-input v-model="form.name" placeholder="请输入配置名" />
        </el-form-item>
        <el-form-item label="存储类型" prop="storage" data-config-key="storage">
          <el-select v-model="form.storage" class="w-full" @change="onStorageChange">
            <el-option label="本地" value="local" />
            <el-option label="S3 兼容(MinIO/OSS)" value="s3" />
            <el-option label="FTP" value="ftp" />
            <el-option label="SFTP" value="sftp" />
          </el-select>
        </el-form-item>
        <template v-if="form.storage === 'local'">
          <el-form-item label="存储根目录" data-config-key="config.basePath">
            <el-input v-model="form.config.basePath" placeholder="如 /data/upload" />
          </el-form-item>
          <el-form-item label="访问域名前缀" data-config-key="config.domain">
            <el-input v-model="form.config.domain" placeholder="如 http://host/upload" />
          </el-form-item>
        </template>
        <template v-else-if="form.storage === 's3'">
          <el-form-item label="endpoint" data-config-key="config.endpoint">
            <el-input v-model="form.config.endpoint" placeholder="如 https://oss-cn.aliyuncs.com" />
          </el-form-item>
          <el-form-item label="region" data-config-key="config.region">
            <el-input v-model="form.config.region" placeholder="如 us-east-1" />
          </el-form-item>
          <el-form-item label="bucket" data-config-key="config.bucket">
            <el-input v-model="form.config.bucket" />
          </el-form-item>
          <el-form-item label="accessKey" data-config-key="config.accessKey">
            <el-input v-model="form.config.accessKey" />
          </el-form-item>
          <el-form-item label="secretKey" data-config-key="config.secretKey">
            <el-input v-model="form.config.secretKey" type="password" show-password />
          </el-form-item>
          <el-form-item label="访问域名前缀" data-config-key="config.domain">
            <el-input v-model="form.config.domain" placeholder="可选，CDN/自定义域名" />
          </el-form-item>
        </template>
        <template v-else-if="form.storage === 'ftp' || form.storage === 'sftp'">
          <el-form-item label="主机" data-config-key="config.host">
            <el-input v-model="form.config.host" placeholder="如 ftp.example.com 或 IP" />
          </el-form-item>
          <el-form-item label="端口" data-config-key="config.port">
            <el-input-number v-model="form.config.port" :min="1" :max="65535" controls-position="right" class="w-full" />
          </el-form-item>
          <el-form-item label="用户名" data-config-key="config.username">
            <el-input v-model="form.config.username" />
          </el-form-item>
          <el-form-item label="密码" data-config-key="config.password">
            <el-input v-model="form.config.password" type="password" show-password />
          </el-form-item>
          <el-form-item label="远程根目录" data-config-key="config.basePath">
            <el-input v-model="form.config.basePath" placeholder="如 /upload" />
          </el-form-item>
          <el-form-item label="访问域名前缀" data-config-key="config.domain">
            <el-input v-model="form.config.domain" placeholder="如 http://host/upload" />
          </el-form-item>
          <el-form-item v-if="form.storage === 'ftp'" label="允许跨主机传输" data-config-key="config.allowSeparateTransferHost">
            <div class="flex flex-col">
              <el-switch v-model="form.config.allowSeparateTransferHost" />
              <span class="text-sm text-[var(--el-text-color-secondary)] mt-1">开启后信任 FTP 服务器返回的不同数据连接主机（NAT/负载均衡/CDN 后的 PASV 需要）；有 SSRF 风险，仅对可信 FTP 开启，默认关闭</span>
            </div>
          </el-form-item>
        </template>
        <el-form-item label="设为主配置" data-config-key="master">
          <el-switch v-model="form.master" active-value="1" inactive-value="0" />
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button type="primary" @click="submitForm">确 定</el-button>
        <el-button @click="cancel">取 消</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="FileConfig">
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { listFileConfig, addFileConfig, updateFileConfig, setFileConfigMaster, delFileConfig } from '@/admin/libs/http_api.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { useConfigDiff } from '@/admin/libs/config_diff.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import * as modal from '@/admin/libs/modal.js'
import useAppStore from '@/admin/store/modules/app.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import { formatDateTime } from '@/shared/libs/lib.js'

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  setMaster: (row) => handleSetMaster(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, `是否确认删除配置"${row.name}"？`, () => handleDelete(row), { width: 280 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const storageLabels = { local: '本地', s3: 'S3 兼容', ftp: 'FTP', sftp: 'SFTP' }

const configList = ref([])
const open = ref(false)
const loading = ref(true)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('infra:file_config', 10),
    name: undefined,
  },
  rules: {
    name: [{ required: true, message: '配置名不能为空', trigger: 'blur' }],
    storage: [{ required: true, message: '请选择存储类型', trigger: 'change' }],
  },
})
const { queryParams, form, rules } = toRefs(data)
const defaultFileConfigForm = () => ({
  storage: 'local',
  master: '0',
  config: {
    basePath: '',
    domain: '',
    endpoint: '',
    region: '',
    bucket: '',
    accessKey: '',
    secretKey: '',
    host: '',
    port: form.value.storage === 'ftp' ? 21 : form.value.storage === 'sftp' ? 22 : null,
    username: '',
    password: '',
    allowSeparateTransferHost: false,
  },
})
const formDiff = useConfigDiff(form, defaultFileConfigForm, {
  ignore: ['id', 'name'],
  enabled: open,
  isModifiedByKey: {
    'config.port': (cur, def) => cur !== undefined && cur !== null && cur !== '' && Number(cur) !== def,
  },
  skipWhen: (path, cur) => {
    const s = cur?.storage
    if (['config.endpoint', 'config.region', 'config.bucket', 'config.accessKey', 'config.secretKey'].includes(path) && s !== 's3') return true
    if (['config.host', 'config.port', 'config.username', 'config.password'].includes(path) && s !== 'ftp' && s !== 'sftp') return true
    if (path === 'config.basePath' && s === 's3') return true
    if (path === 'config.allowSeparateTransferHost' && s !== 'ftp') return true
    return false
  },
})

async function getList() {
  loading.value = true
  const response = await listFileConfig(queryParams.value)
  loading.value = false
  if (!response) return
  // 整表替换前清共用弹层的行内锚点（见 libs/table_popper.js）
  resetTooltip()
  resetConfirm()
  configList.value = response.data.rows
  total.value = response.data.total
}

function cancel() {
  open.value = false
  reset()
}

function reset() {
  form.value = { id: undefined, name: undefined, storage: 'local', config: {}, master: '0' }
  proxy.resetForm('configRef')
}

// 切到 ftp/sftp 时若端口为空，填该协议默认端口（el-input-number 需 Number，避免 undefined 告警）
function onStorageChange(val) {
  if ((val === 'ftp' || val === 'sftp') && !form.value.config.port) {
    form.value.config.port = val === 'ftp' ? 21 : 22
  }
}

function handleQuery() {
  queryParams.value.pageNum = 1
  getList()
}

function resetQuery() {
  proxy.resetForm('queryRef')
  handleQuery()
}

function handleAdd() {
  reset()
  open.value = true
  title.value = '新增存储配置'
}

function handleUpdate(row) {
  reset()
  const config = { ...(row.config || {}) }
  // 加载边界类型归一：存量 API/DB 直配记录的 port 可能是字符串/缺省、allowSeparateTransferHost 可能是字符串，转成 el-input-number(Number|Null) 与 el-switch(Boolean) 期望的类型，避免打开旧记录报错或错误类型回写
  if (row.storage === 'ftp' || row.storage === 'sftp') {
    const portNum = Number(config.port)
    config.port = Number.isFinite(portNum) && config.port !== '' && config.port != null ? portNum : null
  }
  if (row.storage === 'ftp') {
    config.allowSeparateTransferHost = [true, 'true', 1, '1'].includes(config.allowSeparateTransferHost)
  }
  form.value = { ...row, config }
  open.value = true
  title.value = '修改存储配置'
}

function submitForm() {
  proxy.$refs['configRef'].validate(async (valid) => {
    if (!valid) return
    const api = form.value.id !== undefined ? updateFileConfig : addFileConfig
    const res = await api(form.value)
    if (!res) return
    modal.msgSuccess(form.value.id !== undefined ? '修改成功' : '新增成功')
    open.value = false
    getList()
  })
}

async function handleSetMaster(row) {
  const res = await setFileConfigMaster(row.id)
  if (!res) return
  modal.msgSuccess('已设为主配置')
  getList()
}

async function handleDelete(row) {
  const res = await delFileConfig(row.id)
  if (!res) return
  getList()
  modal.msgSuccess('删除成功')
}

getList()
</script>
