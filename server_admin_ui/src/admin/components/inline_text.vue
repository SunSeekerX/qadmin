<template>
  <span class="inline-text-cell inline-flex items-center gap-1 max-w-full min-w-0" data-inline-text @dblclick.stop="startEdit">
    <span v-if="editing" class="inline-flex flex-col max-w-full min-w-0 flex-1 gap-0.5" @click.stop @keydown.stop>
      <span class="inline-flex items-center gap-1 min-w-0 max-w-full">
        <span class="el-input flex-1 min-w-[110px] max-w-full" :class="sizeClass">
          <span class="el-input__wrapper" :class="{ 'is-focus': focused, '!shadow-[0_0_0_1px_var(--el-color-danger)_inset]': error }">
            <input
              ref="inputRef"
              class="el-input__inner"
              :class="mono ? 'font-mono tabular-nums' : ''"
              type="text"
              :value="draft"
              :maxlength="maxlength || undefined"
              :placeholder="placeholder"
              :readonly="saving"
              :aria-label="label || '编辑内容'"
              :aria-invalid="!!error"
              :aria-busy="saving"
              @input="onInput"
              @compositionstart="onCompositionStart"
              @compositionend="onCompositionEnd"
              @focus="focused = true"
              @blur="onBlur"
              @keydown="onKeydown"
            />
          </span>
        </span>
        <button
          type="button"
          class="inline-text-btn inline-text-btn--save shrink-0"
          :disabled="saving"
          title="保存 (Enter)"
          aria-label="保存"
          @mousedown.prevent
          @click.stop="commit"
        >
          <el-icon><Check /></el-icon>
        </button>
        <button
          type="button"
          class="inline-text-btn shrink-0"
          :disabled="saving"
          title="取消 (Esc)"
          aria-label="取消"
          @mousedown.prevent
          @click.stop="cancel"
        >
          <el-icon><Close /></el-icon>
        </button>
      </span>
      <span v-if="error" class="text-[var(--el-color-danger)] leading-snug" role="status">{{ error }}</span>
    </span>
    <template v-else>
      <CopyText
        :value="current"
        :placeholder="placeholder"
        :nowrap="nowrap"
        :class="[mono ? 'font-mono tabular-nums' : '', textClass, 'min-w-0']"
      />
      <button
        v-if="!disabled"
        type="button"
        class="inline-text-trigger shrink-0"
        :title="label ? `直接编辑${label}` : '直接编辑'"
        :aria-label="label ? `直接编辑${label}` : '直接编辑'"
        @click.stop="startEdit"
      >
        <el-icon><Edit /></el-icon>
      </button>
    </template>
  </span>
</template>

<script setup>
import { computed, nextTick, ref, watch } from 'vue'
import { Check, Close, Edit } from '@element-plus/icons-vue'
import { ElMessage } from 'element-plus'

import CopyText from '@/admin/components/CopyText/index.vue'
import useAppStore from '@/admin/store/modules/app.js'

const props = defineProps({
  row: { type: Object, required: true },
  field: { type: String, required: true },
  save: { type: Function, required: true },
  label: { type: String, default: '' },
  placeholder: { type: String, default: '-' },
  disabled: Boolean,
  required: Boolean,
  pattern: { type: RegExp, default: null },
  patternMessage: { type: String, default: '' },
  maxlength: { type: Number, default: 0 },
  trim: { type: Boolean, default: true },
  mono: Boolean,
  nowrap: { type: Boolean, default: true },
  textClass: { type: String, default: '' },
  validate: { type: Function, default: null },
})
const emit = defineEmits(['saved'])
const app = useAppStore()
const sizeClass = computed(() => (app.size ? `el-input--${app.size}` : ''))
const current = computed(() => {
  const value = props.row?.[props.field]
  return value == null ? '' : String(value)
})
const editing = ref(false)
const draft = ref(current.value)
const saving = ref(false)
const error = ref('')
const focused = ref(false)
const inputRef = ref(null)
let cancelling = false
let composing = false
let commitAfterComposition = false

watch(current, (value) => {
  if (!editing.value && !saving.value) draft.value = value
})

const startEdit = async () => {
  if (props.disabled || editing.value || saving.value) return
  cancelling = false
  composing = false
  commitAfterComposition = false
  draft.value = current.value
  error.value = ''
  editing.value = true
  await nextTick()
  inputRef.value?.focus()
  inputRef.value?.select()
}

const onInput = (event) => {
  draft.value = event.target.value
  error.value = ''
}

const onCompositionStart = () => { composing = true }

const onCompositionEnd = (event) => {
  composing = false
  if (!editing.value || cancelling) return
  onInput(event)
  const shouldCommit = commitAfterComposition && !focused.value
  commitAfterComposition = false
  if (shouldCommit) void commit()
}

const cancel = () => {
  if (saving.value) return
  cancelling = true
  composing = false
  commitAfterComposition = false
  draft.value = current.value
  error.value = ''
  editing.value = false
  focused.value = false
}

const commit = async () => {
  if (props.disabled || saving.value || !editing.value || composing) return
  const nextValue = props.trim ? draft.value.trim() : draft.value
  if (nextValue === current.value) {
    error.value = ''
    editing.value = false
    focused.value = false
    return
  }
  if (props.required && !nextValue) {
    error.value = `${props.label || '内容'}不能为空`
    return
  }
  if (props.pattern && !props.pattern.test(nextValue)) {
    error.value = props.patternMessage || `${props.label || '内容'}格式不正确`
    return
  }
  if (props.validate) {
    const customError = props.validate(nextValue)
    if (customError) {
      error.value = customError
      return
    }
  }
  saving.value = true
  error.value = ''
  try {
    const result = await props.save(nextValue)
    if (!result || (typeof result === 'object' && result.code !== undefined && result.code !== 200)) {
      error.value = result?.msg || '保存失败，请回车重试'
      return
    }
    props.row[props.field] = nextValue
    draft.value = nextValue
    editing.value = false
    focused.value = false
    emit('saved', result)
    ElMessage.success('已保存')
  } catch (cause) {
    console.error('[InlineText] 保存失败', cause)
    error.value = cause?.message || '保存失败，请回车重试'
  } finally {
    saving.value = false
  }
}

const onBlur = () => {
  focused.value = false
  if (cancelling || saving.value || !editing.value) return
  if (composing) {
    commitAfterComposition = true
    return
  }
  void commit()
}

const onKeydown = (event) => {
  if (composing || event.isComposing || event.keyCode === 229) return
  if (event.key === 'Enter') {
    event.preventDefault()
    void commit()
  } else if (event.key === 'Escape') {
    event.preventDefault()
    cancel()
  }
}
</script>

<style scoped>
.inline-text-trigger,
.inline-text-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  width: 22px;
  height: 22px;
  padding: 0;
  border: 1px solid transparent;
  border-radius: 4px;
  background: transparent;
  color: var(--el-text-color-secondary);
  font-size: inherit;
  cursor: pointer;
  transition: color 0.15s, background-color 0.15s, opacity 0.15s, border-color 0.15s;
}
.inline-text-trigger {
  opacity: 0.45;
}
.inline-text-cell:hover .inline-text-trigger,
.inline-text-trigger:focus-visible {
  opacity: 1;
  color: var(--el-color-primary);
  background: var(--el-fill-color-light);
}
.inline-text-btn {
  border-color: var(--el-border-color);
  background: var(--el-fill-color-blank);
}
.inline-text-btn:hover:not(:disabled) {
  color: var(--el-text-color-primary);
  border-color: var(--el-border-color-hover);
}
.inline-text-btn--save {
  color: var(--el-color-primary);
  border-color: var(--el-color-primary-light-5);
}
.inline-text-btn--save:hover:not(:disabled) {
  color: #fff;
  background: var(--el-color-primary);
  border-color: var(--el-color-primary);
}
@media (hover: none) {
  .inline-text-trigger {
    opacity: 0.85;
  }
}
</style>
