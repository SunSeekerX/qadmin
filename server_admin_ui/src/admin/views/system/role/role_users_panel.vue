<template>
  <div class="flex h-full min-h-0 flex-1 flex-col gap-2">
    <div v-if="showHeading" class="flex flex-none flex-wrap items-center gap-2">
      <strong class="text-[var(--el-text-color-primary)]">分配用户：{{ displayName }}</strong>
    </div>
    <el-tabs v-model="activeTab" :before-leave="() => !saving" class="role-users-tabs">
      <el-tab-pane v-for="tab in tabs" :key="tab.name" :label="tab.label" :name="tab.name">
        <UserPickerPanel
          v-if="canEdit && activeTab === tab.name"
          :key="`${roleId}:${activeTab}`"
          :ref="(instance) => { if (instance) pickerRef = instance }"
          :request="activeTab === 'available' ? roleApi.unallocatedUserList : roleApi.allocatedUserList"
          :params="params"
          :storage-key="`system:role_users_${activeTab}`"
          :busy="saving"
          :confirm-text="activeTab === 'available' ? '分配选中用户' : '移除选中用户'"
          :confirm-type="activeTab === 'available' ? 'primary' : 'danger'"
          @confirm="save"
          @cancel="$emit('close')"
        />
        <div v-else class="py-6 text-center text-sm text-[var(--el-text-color-secondary)] select-none">没有角色修改权限</div>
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

const props = defineProps({
  roleId: { type: [Number, String], required: true },
  roleName: { type: String, default: '' },
  showHeading: { type: Boolean, default: true },
})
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

const save = async (users) => {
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
    const response = await request({ roleId, userIds: users.map((user) => user.userId).join(',') })
    if (current !== generation || !response) return
    modal.msgSuccess(removing ? '已移除选中用户' : '用户分配成功')
    await pickerRef.value.reload()
  } finally {
    if (current === generation) { saving.value = false; emit('busy', false) }
  }
}

onBeforeUnmount(() => { generation++ })
</script>

<style scoped>
.role-users-tabs {
  display: flex;
  flex: 1 1 auto;
  flex-direction: column;
  min-height: 0;
  height: 100%;
}
.role-users-tabs :deep(.el-tabs__header) {
  flex: none;
  margin-bottom: 8px;
}
.role-users-tabs :deep(.el-tabs__content) {
  flex: 1 1 auto;
  min-height: 0;
  overflow: hidden;
}
.role-users-tabs :deep(.el-tab-pane) {
  display: flex;
  flex-direction: column;
  height: 100%;
  min-height: 0;
}
</style>
