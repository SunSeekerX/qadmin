<template>
  <div class="inline-flex w-full min-w-0 items-center gap-1">
    <el-popover v-if="canBrowse" v-model:visible="visible" trigger="click" placement="bottom-start" width="min(760px, calc(100vw - 24px))" :disabled="disabled" :persistent="false" :popper-options="popperOptions">
      <template #reference>
        <el-button class="w-full min-w-0 !justify-start" :disabled="disabled" :title="selectedLabel" icon="User" aria-haspopup="dialog"><span class="truncate">{{ selectedLabel || placeholder }}</span></el-button>
      </template>
      <div v-if="visible" class="h-[min(560px,70dvh)]">
        <UserPickerPanel :multiple="false" :selectable="canSelect" :allow-super-admin="allowManualId" :storage-key="storageKey" @confirm="choose" @cancel="visible = false">
          <template v-if="allowManualId" #extra>
            <div class="flex flex-none flex-wrap items-center gap-2 border-t pt-2">
              <span class="text-sm">历史用户编号</span>
              <el-input-number v-model="manualId" :min="1" :precision="0" :controls="false" class="field-w-28" aria-label="历史用户编号" />
              <el-button :disabled="!Number.isSafeInteger(manualId) || manualId < 1" @click="chooseId">按编号筛选</el-button>
            </div>
          </template>
        </UserPickerPanel>
      </div>
    </el-popover>
    <el-input-number v-else :model-value="modelValue == null || modelValue === '' ? null : Number(modelValue)" :controls="false" :min="1" :precision="0" :disabled="disabled" class="w-full" :placeholder="placeholder" title="无用户查询权限，可沿用用户编号" @update:model-value="changeId" />
    <el-button v-if="modelValue != null && modelValue !== ''" icon="Close" circle class="!ml-0" :disabled="disabled" aria-label="清除所选用户" @click="clear" />
  </div>
</template>

<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue'

import { getUser } from '@/admin/libs/http_api.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import * as modal from '@/admin/libs/modal.js'
import UserPickerPanel from './user_picker_panel.vue'

const props = defineProps({
  modelValue: { type: [Number, String], default: undefined },
  placeholder: { type: String, default: '选择用户' },
  storageKey: { type: String, default: 'system:user_select' },
  contactField: { type: String, default: '' },
  allowManualId: Boolean,
  disabled: Boolean,
})
const emit = defineEmits(['update:modelValue', 'change'])
const visible = ref(false)
const selectedUser = ref(null)
const manualId = ref(null)
const popperOptions = { modifiers: [{ name: 'preventOverflow', options: { altAxis: true, tether: false, padding: 8, rootBoundary: 'viewport' } }] }
const canBrowse = computed(() => hasPermiOr(['system:user:query']))
const selectedLabel = computed(() => {
  if (props.modelValue == null || props.modelValue === '') return ''
  const user = selectedUser.value
  if (!user || String(user.userId) !== String(props.modelValue)) return `用户 #${props.modelValue}`
  return user.nickName ? `${user.nickName}（${user.userName}）` : user.userName
})
const canSelect = user => !props.contactField || !!user[props.contactField]
const choose = users => {
  const user = users[0]
  if (!props.allowManualId && Number(user.userId) === 1) return
  selectedUser.value = user
  emit('update:modelValue', user.userId)
  emit('change', user.userId, user)
  visible.value = false
}
const changeId = value => {
  if (!props.allowManualId && Number(value) === 1) { modal.msgWarning('超级管理员不可选择'); return }
  selectedUser.value = null
  emit('update:modelValue', value ?? undefined)
  emit('change', value ?? undefined)
}
const chooseId = () => { if (Number.isSafeInteger(manualId.value) && manualId.value > 0) choose([{ userId: manualId.value, userName: `用户 #${manualId.value}` }]) }
const clear = () => { changeId(undefined); visible.value = false }
let generation = 0
watch(() => props.modelValue, async value => {
  const current = ++generation
  if (value == null || value === '') { selectedUser.value = null; return }
  if (String(selectedUser.value?.userId) === String(value) || !canBrowse.value) return
  const response = await getUser(value)
  if (current === generation && response) selectedUser.value = response.data.user
}, { immediate: true })
onBeforeUnmount(() => { generation++ })
</script>
