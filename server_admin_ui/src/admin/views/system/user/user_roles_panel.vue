<template>
  <div class="flex h-full min-h-0 flex-col gap-3">
    <div class="flex-none">
      <strong>分配角色：{{ user.nickName ? `${user.nickName}（${user.userName}）` : user.userName }}</strong>
      <div class="mt-1 text-sm text-[var(--el-text-color-secondary)]">已选 {{ selectedIds.length }} 个角色，保存后生效。</div>
    </div>
    <el-input v-model="keyword" placeholder="搜索角色名称 / 权限字符" clearable :disabled="saving" class="field-w-72 max-w-full flex-none" />
    <el-alert v-if="error" :title="error" type="error" :closable="false" class="flex-none" />
    <VirtualTable ref="tableRef" v-loading="loading" :data="visibleRoles" row-key="roleId" height="100%" class="min-h-0 flex-1" @row-click="clickRow" @selection-change="selectionChanged">
      <VirtualTableColumn type="selection" reserve-selection width="48" :selectable="() => !saving" />
      <VirtualTableColumn prop="roleName" label="角色名称" min-width="180" show-overflow-tooltip />
      <VirtualTableColumn prop="roleKey" label="权限字符" min-width="160" show-overflow-tooltip />
      <VirtualTableColumn label="状态" width="90"><template #default="{ row }"><el-tag :type="String(row.status) === '0' ? 'success' : 'info'">{{ String(row.status) === '0' ? '正常' : '停用' }}</el-tag></template></VirtualTableColumn>
    </VirtualTable>
    <div class="flex flex-none justify-end gap-1">
      <el-button :disabled="saving" @click="$emit('cancel')">取消</el-button>
      <el-button v-if="error" class="!ml-0" @click="load">重新加载</el-button>
      <el-button type="primary" class="!ml-0" :loading="saving" :disabled="loading || !!error" @click="save">保存角色</el-button>
    </div>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, ref, watch } from 'vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { getAuthRole, updateAuthRole } from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'

const props = defineProps({ userId: { type: [String, Number], required: true } })
const emit = defineEmits(['cancel', 'saved', 'busy'])
const user = ref({ userName: '', nickName: '' })
const roles = ref([])
const keyword = ref('')
const selectedIds = ref([])
const loading = ref(true)
const saving = ref(false)
const error = ref('')
const tableRef = ref(null)
let generation = 0
let restoring = false
const visibleRoles = computed(() => {
  const search = keyword.value.trim().toLowerCase()
  return roles.value.filter(role => role.roleName.toLowerCase().includes(search) || role.roleKey.toLowerCase().includes(search))
})
const selectionChanged = rows => { if (!restoring) selectedIds.value = rows.map(role => role.roleId) }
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
  roles.value.filter(role => role.flag).forEach(role => tableRef.value.toggleRowSelection(role, true))
  selectedIds.value = roles.value.filter(role => role.flag).map(role => role.roleId)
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
