<template>
  <div class="flex h-full min-h-0 flex-1 flex-col gap-2">
    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="statusFilter"
      quick-label="状态"
      :disabled="saving"
      @quick-change="(value) => { statusFilter = value }"
      @submit="() => {}"
    >
      <template #headerRight>
        <span class="text-[var(--el-text-color-secondary)]">目标用户：<strong class="text-[var(--el-text-color-primary)]">{{ user.nickName ? `${user.nickName}（${user.userName}）` : user.userName || '-' }}</strong></span>
        <AdminStatusDot type="primary" :label="`已选 ${selectedIds.length} 个角色`" />
      </template>

      <el-input
        v-model="keyword"
        placeholder="搜索角色名称 / 权限字符"
        aria-label="搜索角色名称或权限字符"
        clearable
        :disabled="saving"
        class="!w-[240px] max-w-full"
      />

      <template #actions>
        <el-button v-if="keyword || statusFilter" :disabled="saving" @click="resetFilter">重置</el-button>
        <el-button :loading="loading" :disabled="saving" @click="load">刷新</el-button>
      </template>
    </AdminFilterBar>

    <el-alert v-if="error" :title="error" type="error" :closable="false" class="flex-none" />

    <div class="min-h-0 flex-1">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="visibleRoles"
        row-key="roleId"
        height="100%"
        @row-click="clickRow"
        @selection-change="selectionChanged"
      >
        <VirtualTableColumn type="selection" reserve-selection width="48" :selectable="() => !saving" />
        <VirtualTableColumn prop="roleName" label="角色名称" min-width="200">
          <template #default="{ row }">
            <CopyText :value="row.roleName" class="font-medium text-[var(--el-text-color-primary)]" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="roleKey" label="权限字符" min-width="180">
          <template #default="{ row }">
            <CopyText :value="row.roleKey" class="font-mono" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="100">
          <template #default="{ row }">
            <AdminStatusDot
              :type="String(row.status) === '0' ? 'success' : 'info'"
              :label="String(row.status) === '0' ? '正常' : '停用'"
              :pulse="String(row.status) === '0'"
            />
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <div class="flex flex-none items-center justify-end gap-2 border-0 border-t border-solid border-[var(--el-border-color-lighter)] pt-2 [&_.el-button+_.el-button]:!ml-0">
      <el-button :disabled="saving" @click="$emit('cancel')">取消</el-button>
      <el-button v-if="error" @click="load">重新加载</el-button>
      <el-button type="primary" :loading="saving" :disabled="loading || !!error" @click="save">保存角色</el-button>
    </div>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, ref, watch } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { getAuthRole, updateAuthRole } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'

const props = defineProps({ userId: { type: [String, Number], required: true } })
const emit = defineEmits(['cancel', 'saved', 'busy'])

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'warning' },
]

const user = ref({ userName: '', nickName: '' })
const roles = ref([])
const keyword = ref('')
const statusFilter = ref('')
const selectedIds = ref([])
const loading = ref(true)
const saving = ref(false)
const error = ref('')
const tableRef = ref(null)
let generation = 0
let restoring = false

const visibleRoles = computed(() => {
  const search = keyword.value.trim().toLowerCase()
  return roles.value.filter((role) => {
    if (statusFilter.value !== '' && String(role.status) !== statusFilter.value) return false
    if (!search) return true
    return role.roleName.toLowerCase().includes(search) || role.roleKey.toLowerCase().includes(search)
  })
})

const resetFilter = () => {
  keyword.value = ''
  statusFilter.value = ''
}

const selectionChanged = (rows) => { if (!restoring) selectedIds.value = rows.map((role) => role.roleId) }

const clickRow = (row, column, event) => {
  if (loading.value || saving.value || event.target.closest('button, a, input, label, .el-checkbox') || window.getSelection()?.toString()) return
  tableRef.value.toggleRowSelection(row)
}

const load = async () => {
  const current = ++generation
  saving.value = false
  emit('busy', false)
  loading.value = true
  error.value = ''
  keyword.value = ''
  statusFilter.value = ''
  selectedIds.value = []
  const response = await getAuthRole(props.userId)
  if (current !== generation) return
  if (!response) { roles.value = []; loading.value = false; error.value = '角色加载失败，请重新加载'; return }
  restoring = true
  tableRef.value?.clearSelection()
  user.value = response.data.user
  roles.value = response.data.roles
  await nextTick()
  if (current !== generation) return
  roles.value.filter((role) => role.flag).forEach((role) => tableRef.value.toggleRowSelection(role, true))
  selectedIds.value = roles.value.filter((role) => role.flag).map((role) => role.roleId)
  restoring = false
  loading.value = false
}

const save = async () => {
  if (loading.value || saving.value || error.value) return
  const current = generation
  const submitted = { userId: props.userId, roleIds: selectedIds.value.join(',') }
  saving.value = true
  emit('busy', true)
  try {
    const response = await updateAuthRole(submitted)
    if (current !== generation || !response) return
    modal.msgSuccess('角色分配成功')
    emit('saved')
  } finally {
    if (current === generation) { saving.value = false; emit('busy', false) }
  }
}

watch(() => props.userId, load, { immediate: true })
onBeforeUnmount(() => { generation++ })
</script>
