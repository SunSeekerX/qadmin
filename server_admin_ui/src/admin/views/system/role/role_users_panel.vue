<template>
  <div class="flex h-full min-h-0 flex-col gap-3">
    <div v-if="showHeading" class="flex flex-none flex-wrap items-center gap-2">
      <strong>分配用户：{{ displayName }}</strong>
      <span class="text-sm text-[var(--el-text-color-secondary)]">选择用户后直接分配，无需跳转用户管理。</span>
    </div>
    <el-tabs v-model="activeTab" :before-leave="() => !saving" class="dialog-tabs-fixed">
      <el-tab-pane v-for="tab in tabs" :key="tab.name" :label="tab.label" :name="tab.name">
      <UserPickerPanel
        v-if="canEdit && activeTab === tab.name" :key="`${roleId}:${activeTab}`" :ref="instance => { if (instance) pickerRef = instance }" :request="activeTab === 'available' ? roleApi.unallocatedUserList : roleApi.allocatedUserList" :params="params"
        :storage-key="`system:role_users_${activeTab}`" :busy="saving" :confirm-text="activeTab === 'available' ? '分配选中用户' : '移除选中用户'" :confirm-type="activeTab === 'available' ? 'primary' : 'danger'"
        @confirm="save" @cancel="$emit('close')"
      />
      <el-empty v-else description="没有角色修改权限" />
      </el-tab-pane>
    </el-tabs>
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue'

import * as roleApi from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import UserPickerPanel from '../components/user_picker_panel.vue'

const props = defineProps({ roleId: { type: [Number, String], required: true }, roleName: { type: String, default: '' }, showHeading: { type: Boolean, default: true } })
const emit = defineEmits(['close', 'busy'])
const activeTab = ref('available')
const tabs = [{ name: 'available', label: '添加用户' }, { name: 'assigned', label: '已分配用户' }]
const saving = ref(false)
const pickerRef = ref(null)
const loadedName = ref('')
const displayName = computed(() => props.roleName || loadedName.value || '当前角色')
const params = computed(() => ({ roleId: props.roleId }))
const canEdit = computed(() => hasPermiOr(['system:role:edit']))
let generation = 0
watch(() => props.roleId, async () => {
  const current = ++generation
  saving.value = false
  emit('busy', false)
  activeTab.value = 'available'
  loadedName.value = ''
  if (!props.roleName) {
    const response = await roleApi.getRole(props.roleId)
    if (current === generation && response) loadedName.value = response.data.roleName
  }
}, { immediate: true })
const save = async users => {
  if (saving.value) return
  const current = generation
  const roleId = props.roleId
  const removing = activeTab.value === 'assigned'
  saving.value = true
  emit('busy', true)
  try {
    if (removing) {
      try { await modal.confirm(`确认将 ${users.length} 位用户从“${displayName.value}”移除？`) } catch { return }
      if (current !== generation) return
    }
    const request = removing ? roleApi.authUserCancelAll : roleApi.authUserSelectAll
    const response = await request({ roleId, userIds: users.map(user => user.userId).join(',') })
    if (current !== generation || !response) return
    modal.msgSuccess(removing ? '已移除选中用户' : '用户分配成功')
    await pickerRef.value.reload()
  } finally {
    if (current === generation) { saving.value = false; emit('busy', false) }
  }
}
onBeforeUnmount(() => { generation++ })
</script>
