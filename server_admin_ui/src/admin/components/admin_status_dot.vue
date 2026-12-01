<template>
  <span class="admin-status-dot inline-flex items-center gap-1.5 rounded-full px-2.5 py-0.5 font-medium leading-snug whitespace-nowrap" :class="`admin-status-dot--${type}`">
    <span class="admin-status-dot__bullet shrink-0 rounded-full" :class="{ 'admin-status-dot__bullet--pulse': pulse }" aria-hidden="true" />
    <span><slot>{{ label }}</slot></span>
  </span>
</template>

<script setup>
defineProps({
  type: { type: String, default: 'info' },
  label: { type: String, default: '' },
  pulse: { type: Boolean, default: false },
})
</script>

<style scoped>
.admin-status-dot {
  --dot-color: var(--el-color-info);
  font-size: var(--admin-font-reference, 14px);
  color: color-mix(in srgb, var(--dot-color) 72%, var(--el-text-color-primary));
  background: color-mix(in srgb, var(--dot-color) 12%, transparent);
  border: 1px solid color-mix(in srgb, var(--dot-color) 28%, transparent);
}
.admin-status-dot--success { --dot-color: var(--el-color-success); }
.admin-status-dot--warning { --dot-color: var(--el-color-warning); }
.admin-status-dot--danger { --dot-color: var(--el-color-danger); }
.admin-status-dot--primary { --dot-color: var(--el-color-primary); }
.admin-status-dot--info { --dot-color: var(--el-color-info); }
.admin-status-dot__bullet {
  width: 7px;
  height: 7px;
  background: var(--dot-color);
}
.admin-status-dot__bullet--pulse {
  box-shadow: 0 0 0 3px color-mix(in srgb, var(--dot-color) 25%, transparent);
}
</style>
