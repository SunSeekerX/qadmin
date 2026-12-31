<!-- 点遮罩不关 v2: 遮罩文案 + 晃动 + 真实双击关闭 + Esc 拦截抖动
     替换全局 ElDialog: closeOnClickModal=false 时自动给 overlay 加 dialog-mask-lock、双模式及禁 Esc 标记，并把 handleClose 绑定到 overlay -->
<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue'
import { ElDialog as EpDialog } from 'element-plus'

import {
  DBLCLICK_CLASS,
  LOCK_CLASS,
  NO_ESC_CLASS,
  STRICT_CLASS,
  registerDialogMaskCloseHandler,
  unregisterDialogMaskCloseHandler,
} from '@/admin/libs/dialog_mask_lock.js'

defineOptions({ inheritAttrs: false })

const props = defineProps({
  closeOnClickModal: { type: [Boolean, String], default: true },
  showClose: { type: [Boolean, String], default: true },
  closeOnPressEscape: { type: [Boolean, String], default: undefined },
  modalClass: { type: [String, Array, Object], default: '' },
  maskLockStrict: { type: Boolean, default: false },
  strictMaskLock: { type: Boolean, default: false },
  doubleClickClose: { type: Boolean, default: true },
})

const inner = ref(null)
const isFalseProp = (v) => v === false || v === 'false'

const locked = computed(() => isFalseProp(props.closeOnClickModal))
const allowShowClose = computed(() => !isFalseProp(props.showClose))
const allowPressEscape = computed(() => {
  if (props.closeOnPressEscape !== undefined) return !isFalseProp(props.closeOnPressEscape)
  if (!allowShowClose.value || props.maskLockStrict || props.strictMaskLock) return false
  return true
})
const strictLocked = computed(
  () =>
    props.maskLockStrict ||
    props.strictMaskLock ||
    !props.doubleClickClose ||
    !allowShowClose.value ||
    !allowPressEscape.value,
)
const noEsc = computed(() => !allowPressEscape.value)

const mergedModalClass = computed(() => {
  if (!locked.value) return props.modalClass
  const injected = [LOCK_CLASS, strictLocked.value ? STRICT_CLASS : DBLCLICK_CLASS]
  if (noEsc.value) injected.push(NO_ESC_CLASS)
  const extra = props.modalClass
  if (!extra) return injected.join(' ')
  if (typeof extra === 'string') {
    const classes = extra.split(/\s+/).filter(Boolean)
    for (const cls of injected) {
      if (!classes.includes(cls)) classes.push(cls)
    }
    return classes.join(' ')
  }
  return [extra, ...injected]
})

let boundOverlay = null
const syncCloseHandler = () => {
  const dialogEl = inner.value?.dialogContentRef?.$el
  const overlay = dialogEl instanceof Element ? dialogEl.closest('.el-overlay') : null
  if (boundOverlay && boundOverlay !== overlay) {
    unregisterDialogMaskCloseHandler(boundOverlay)
    boundOverlay = null
  }
  if (overlay) {
    registerDialogMaskCloseHandler(overlay, () => inner.value?.handleClose?.())
    boundOverlay = overlay
  }
}

watch(
  () => [inner.value?.visible, inner.value?.dialogContentRef, locked.value],
  syncCloseHandler,
  { flush: 'post' },
)

onBeforeUnmount(() => {
  if (boundOverlay) {
    unregisterDialogMaskCloseHandler(boundOverlay)
    boundOverlay = null
  }
})

// 透传 EP 原公开面: 调用方可能通过 dialogContentRef.$el 量宽/聚焦
defineExpose({
  get visible() {
    return inner.value?.visible
  },
  get dialogContentRef() {
    return inner.value?.dialogContentRef
  },
  resetPosition: (...args) => inner.value?.resetPosition?.(...args),
  handleClose: (...args) => inner.value?.handleClose?.(...args),
})
</script>

<template>
  <EpDialog
    ref="inner"
    v-bind="$attrs"
    :show-close="allowShowClose"
    :close-on-press-escape="allowPressEscape"
    :close-on-click-modal="!locked"
    :modal-class="mergedModalClass"
  >
    <template v-for="(_, name) in $slots" #[name]="slotProps">
      <slot :name="name" v-bind="slotProps || {}" />
    </template>
  </EpDialog>
</template>
