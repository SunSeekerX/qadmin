<template>
  <div>
    <div class="table-toolbar">
      <div class="table-toolbar__actions">
      <el-button type="primary" @click="openDialog()" v-if="hasPermiOr(['biz:proxy:add'])">新增分组</el-button>
      <el-popconfirm v-if="selectedIds.length && hasPermiOr(['biz:proxy:remove'])" :title="`确定删除选中的 ${selectedIds.length} 个分组?`" @confirm="handleBatchDelete">
        <template #reference><el-button type="danger" plain>批量删除({{ selectedIds.length }})</el-button></template>
      </el-popconfirm>
      </div>
    </div>

    <VirtualTable row-key="id" ref="tableRef" :data="store.groups" v-loading="store.initLoading" border :height="tableMaxHeight" @selection-change="handleSelectionChange">
      <VirtualTableColumn type="selection" width="40" />
      <VirtualTableColumn prop="id" label="ID" width="80" show-overflow-tooltip>
        <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.id)">{{ row.id }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="name" label="名称" min-width="150" show-overflow-tooltip>
        <template #default="{ row }"><span class="cursor-pointer" @click="copy(row.name)">{{ row.name }}</span></template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="description" label="描述" min-width="200" show-overflow-tooltip />
      <!-- 纯展示标签用 span + tag()：el-tag 渲染出来就是 <span class="el-tag">，class 一致视觉相同、0 组件实例 -->
      <VirtualTableColumn label="状态" width="80">
        <template #default="{ row }">
          <span :class="tag({ type: row.status === 1 ? 'success' : 'info' })">{{ row.status === 1 ? '启用' : '禁用' }}</span>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn prop="sort" label="排序" width="120" sortable><template #default="{ row }"><InlineNumber :row="row" field="sort" :min="0" :disabled="!(hasPermiOr(['biz:proxy:edit']))" :save="value => httpApis.updateProxyGroupApi(row.id, { sort: value })" /></template></VirtualTableColumn>
      <!-- 操作列纯 HTML button + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js -->
      <VirtualTableColumn align="left" class-name="table-action-cell" label="操作" width="150" :fixed="isMobile ? false : 'right'">
        <template #default="{ row }">
          <div class="table-actions table-action-row" @click="onActionClick($event, row)">
            <button v-if="hasPermiOr(['biz:proxy:edit'])" type="button" :class="btn({ link: true, type: 'primary' })" data-act="edit">编辑</button>
            <button v-if="hasPermiOr(['biz:proxy:remove'])" type="button" :class="btn({ link: true, type: 'danger' })" data-act="delete">删除</button>
          </div>
        </template>
      </VirtualTableColumn>
    </VirtualTable>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />

    <el-dialog v-model="dialogVisible" destroy-on-close :show-close="!submitting" :close-on-click-modal="false" :close-on-press-escape="!submitting" :title="editingId ? '编辑分组' : '新增分组'" :width="isMobile ? '95%' : '680px'">
      <el-form :disabled="submitting" :inert="submitting" :model="form" label-width="auto">
        <el-form-item label="名称" required>
          <el-input v-model="form.name" placeholder="分组名称" />
        </el-form-item>
        <el-form-item label="描述">
          <el-input v-model="form.description" type="textarea" :rows="2" placeholder="分组描述" />
        </el-form-item>
        <el-form-item label="状态">
          <el-select v-model="form.status" style="width: 100%">
            <el-option label="启用" :value="1" />
            <el-option label="禁用" :value="0" />
          </el-select>
        </el-form-item>
        <el-form-item label="排序">
          <el-input-number v-model="form.sort" :min="0" />
        </el-form-item>
      </el-form>
      <div class="mt-4">
        <div class="text-sm font-medium text-t-secondary mb-2">传输配置（覆盖全局默认）</div>
        <TransportConfigForm ref="transportEditor" :saving="submitting" v-model="form.transportConfig" :inherited="store.transportConfig" />
      </div>
      <template #footer>
        <el-button :disabled="submitting" text type="info" @click="form.transportConfig = {}; ElMessage.success('已重置为默认')" class="!float-left">重置传输配置</el-button>
        <el-button :disabled="submitting" @click="dialogVisible = false">取消</el-button>
        <el-button type="primary" plain @click="handleSubmit(false)" :loading="submitting">保存</el-button>
        <el-button type="primary" @click="handleSubmit(true)" :loading="submitting">保存并且关闭</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup>
import { ref, computed, watch } from 'vue'
import { ElMessage } from 'element-plus'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import useAppStore from '@/admin/store/modules/app.js'
import { useTableMaxHeight } from '@/admin/libs/composables.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { copyToClipboard } from '@/admin/libs/modal.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import * as httpApis from '../http_api.js'
import { useProxyPoolStore } from '../store.js'
import TransportConfigForm from './transport_config_form.vue'

const store = useProxyPoolStore()
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')
const tableRef = ref(null)
const tableMaxHeight = useTableMaxHeight(tableRef)

// 纯 HTML 按钮/标签的 class + 整格事件委托 [人工决策-2026-08-08 12:54:53]，机制见 libs/table_popper.js
// btn/tag 尺寸档位从 appStore.size 派生（与 main.js 的 app.use(ElementPlus, computed(...)) 同源），不写死
const { btn, tag, openConfirm, resetTooltip, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => openDialog(row),
  // 破坏性操作走共用单实例 popconfirm，文案与原 el-popconfirm 逐字一致
  delete: (row, el) => openConfirm(el, '确定删除？', () => handleDelete(row.id), { width: 150, confirmButtonType: 'danger' }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl) return
  if (actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

// 行集合变化后清共用弹层的行内锚点：本表数据来自 store（无本地 list 赋值点），靠 watch 行数/首尾 id 兜。
// 锚点是行内 DOM，行被卸载后成游离节点（见 libs/table_popper.js）
watch(() => store.groups.map(g => g.id).join(','), () => {
  resetTooltip()
  resetConfirm()
})

// [人工决策-2026-08-05 10:52:31] 复制收口到 admin/libs/modal.js 的 copyToClipboard(底层 shared/libs/clipboard.js)
const copy = (val) => { if (val == null || val === '') return; copyToClipboard(String(val), { silent: true }) }

const selectedIds = ref([])
const handleSelectionChange = (rows) => { selectedIds.value = rows.map(r => r.id) }

const handleBatchDelete = async () => {
  let success = 0
  for (const id of selectedIds.value) {
    const res = await httpApis.deleteProxyGroupApi(id)
    if (!res) continue
    if (res.code === 200) { store.removeGroup(id); success++ }
  }
  if (success) ElMessage.success(`成功删除 ${success} 个`)
  selectedIds.value = []
}

const dialogVisible = ref(false)
const editingId = ref(null)
const submitting = ref(false)
const transportEditor = ref(null)
const form = ref({ name: '', description: '', status: 1, sort: 0, transportConfig: {} })

const openDialog = (row) => {
  if (row) {
    editingId.value = row.id
    form.value = { name: row.name, description: row.description, status: row.status, sort: row.sort, transportConfig: row.transportConfig ? { ...row.transportConfig } : {} }
  } else {
    editingId.value = null
    form.value = { name: '', description: '', status: 1, sort: 0, transportConfig: {} }
  }
  dialogVisible.value = true
}

// closeAfter=true 保存后关弹窗；false 只保存、留在弹窗继续改（新建成功后切成编辑态）
const handleSubmit = async (closeAfter = true) => {
  if (submitting.value) return
  if (!form.value.name?.trim()) { ElMessage.error('请填写名称'); return }
  submitting.value = true
  try {
    if (editingId.value) {
      const res = await httpApis.updateProxyGroupApi(editingId.value, form.value)
      if (!res || res.code !== 200) return
      const patchData = { ...form.value }
      if (patchData.transportConfig) {
        const cleaned = {}
        for (const [k, v] of Object.entries(patchData.transportConfig)) {
          if (v !== null && v !== undefined) cleaned[k] = v
        }
        patchData.transportConfig = Object.keys(cleaned).length ? cleaned : null
      }
      store.patchGroup(editingId.value, patchData)
    } else {
      const res = await httpApis.createProxyGroupApi(form.value)
      if (!res || res.code !== 200) return
      if (res.data?.id) editingId.value = res.data.id
      store.refreshInit()
    }
    transportEditor.value?.markSaved()
    ElMessage.success('保存成功')
    if (closeAfter) dialogVisible.value = false
  } finally {
    submitting.value = false
  }
}

const handleDelete = async (id) => {
  const res = await httpApis.deleteProxyGroupApi(id)
  if (!res || res.code !== 200) return
  ElMessage.success('删除成功')
  store.removeGroup(id)
}
</script>
