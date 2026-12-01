<template>
  <span class="inline-flex flex-col max-w-full" data-inline-number>
    <span class="el-input !field-w-24 max-w-full" :class="sizeClass">
      <span class="el-input__wrapper" :class="{ 'is-focus': focused, '!shadow-[0_0_0_1px_var(--el-color-danger)_inset]': error }">
        <input
          class="el-input__inner font-mono"
          type="text"
          inputmode="numeric"
          :value="draft"
          :disabled="disabled"
          :readonly="saving"
          :aria-label="label"
          :aria-invalid="!!error"
          :aria-busy="saving"
          :title="error || '回车或离开输入框保存'"
          @input="input"
          @focus="focused = true"
          @blur="blur"
          @change="commit"
          @keydown.enter.prevent="commit"
          @keydown.esc.prevent="reset"
          @click.stop
        />
      </span>
    </span>
    <span v-if="error" class="text-red-600 dark:text-red-300 text-xs" role="status">未保存,回车重试</span>
  </span>
</template>

<script setup>
import { computed, ref, watch } from 'vue'
import { ElMessage } from 'element-plus'

import useAppStore from '@/admin/store/modules/app.js'

const props = defineProps({
  row: { type: Object, required: true },
  field: { type: String, required: true },
  save: { type: Function, required: true },
  label: { type: String, default: '排序值' },
  disabled: Boolean,
  min: Number,
  max: Number,
})
const emit = defineEmits(['saved'])
const app = useAppStore()
const sizeClass = computed(() => app.size ? `el-input--${app.size}` : '')
const current = computed(() => String(props.row[props.field] ?? 0))
const draft = ref(current.value)
const saving = ref(false)
const error = ref('')
const focused = ref(false)
watch(current, (value, previous) => {
  if (!saving.value && draft.value === previous) draft.value = value
})
const input = event => {
  draft.value = event.target.value
  error.value = ''
}
const reset = () => {
  if (saving.value) return
  draft.value = current.value
  error.value = ''
}
const commit = async () => {
  if (props.disabled || saving.value || draft.value === current.value) return
  const value = Number(draft.value)
  if (!/^-?\d+$/.test(draft.value) || !Number.isSafeInteger(value) || (props.min !== undefined && value < props.min) || (props.max !== undefined && value > props.max)) {
    error.value = props.min !== undefined && value < props.min ? `请输入不小于 ${props.min} 的整数` : props.max !== undefined && value > props.max ? `请输入不大于 ${props.max} 的整数` : '请输入有效整数'
    return
  }
  if (value === Number(current.value)) {
    draft.value = current.value
    error.value = ''
    return
  }
  saving.value = true
  try {
    const result = await props.save(value)
    if (result !== true && result?.code !== 200) {
      error.value = result?.msg || '保存失败,请回车重试'
      return
    }
    props.row[props.field] = value
    draft.value = String(value)
    error.value = ''
    emit('saved', result)
    ElMessage.success('已保存')
  } catch (cause) {
    console.error('[InlineNumber] 保存失败', cause)
    error.value = '保存失败,请回车重试'
  } finally {
    saving.value = false
  }
}
const blur = () => {
  focused.value = false
  void commit()
}
</script>
