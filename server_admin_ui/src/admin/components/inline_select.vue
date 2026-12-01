<template>
  <div data-inline-select :class="attrs.class" :style="attrs.style" @click.stop>
    <el-select-v2
      v-if="editing"
      ref="editor"
      v-bind="selectAttrs()"
      :model-value="modelValue"
      :options="options"
      :disabled="disabled"
      :loading="loading"
      :placeholder="placeholder"
      :persistent="false"
      class="w-full"
      @update:model-value="emit('update:modelValue', $event)"
      @change="changed"
      @visible-change="visibleChanged"
    >
      <template v-for="(_, name) in $slots" #[name]="scope"><slot :name="name" v-bind="scope ?? {}" /></template>
    </el-select-v2>
    <button
      v-else
      type="button"
      class="w-full flex items-center justify-between gap-1 border-0 bg-transparent p-0 text-left text-inherit cursor-pointer disabled:cursor-not-allowed disabled:opacity-60"
      style="font-size: inherit; font-family: inherit;"
      :disabled="disabled || loading"
      :aria-label="attrs['aria-label'] ?? placeholder"
      :title="attrs.title"
      aria-haspopup="listbox"
      :aria-expanded="false"
      @click="open"
      @keydown.down.prevent="open"
    >
      <span class="min-w-0 truncate" :class="selected ? 'text-[var(--el-text-color-primary)]' : 'text-[var(--el-text-color-secondary)]'">
        <span v-if="loading">加载中...</span>
        <slot v-else name="label" :label="label" :value="modelValue"><span>{{ label }}</span></slot>
      </span>
      <el-icon v-if="!disabled" class="shrink-0 text-[var(--el-text-color-secondary)]" aria-hidden="true"><ArrowDown /></el-icon>
    </button>
  </div>
</template>

<script setup>
import { computed, nextTick, ref, useAttrs } from 'vue'
import { ArrowDown } from '@element-plus/icons-vue'

defineOptions({ inheritAttrs: false })
const props = defineProps({
  modelValue: { default: undefined },
  options: { type: Array, required: true },
  disabled: Boolean,
  loading: Boolean,
  placeholder: { type: String, default: '' },
})
const emit = defineEmits(['update:modelValue', 'change', 'visible-change'])
const attrs = useAttrs()
const editing = ref(false)
const editor = ref(null)
const selected = computed(() => props.options.find(option => Object.is(option.value, props.modelValue)))
const label = computed(() => selected.value?.label ?? (props.modelValue != null && props.modelValue !== '' ? String(props.modelValue) : props.placeholder))
const selectAttrs = () => Object.fromEntries(Object.entries(attrs).filter(([key]) => key !== 'class' && key !== 'style'))
const open = async () => {
  if (props.disabled || props.loading || editing.value) return
  editing.value = true
  emit('visible-change', true)
  await nextTick()
  editor.value?.focus()
  if (editor.value && !editor.value.expanded) editor.value.toggleMenu()
}
const visibleChanged = (visible) => {
  if (!visible && editing.value) {
    editing.value = false
    emit('visible-change', false)
  }
}
const changed = (value) => {
  emit('change', value)
  visibleChanged(false)
}
</script>
