<template>
  <div class="flex h-full min-h-0 flex-col gap-2">
    <el-form :model="query" inline class="flex flex-none flex-wrap gap-1" @submit.prevent="search">
      <el-input v-model="query.userName" class="field-w-36 max-w-full" placeholder="搜索登录账号" aria-label="登录账号" clearable @keyup.enter="search" @clear="search" :disabled="busy" />
      <el-input v-model="query.phonenumber" class="field-w-32 max-w-full" placeholder="搜索手机号" aria-label="手机号" clearable @keyup.enter="search" @clear="search" :disabled="busy" />
      <el-button type="primary" icon="Search" :loading="loading" :disabled="busy" @click="search">搜索</el-button>
      <el-button :disabled="busy" class="!ml-0" @click="reset">重置</el-button>
    </el-form>
    <el-alert v-if="error" :title="error" type="error" :closable="false" class="flex-none" />
    <div class="flex flex-none flex-wrap items-center gap-1">
      <Pagination v-if="total > 0" :total="total" v-model:page="query.pageNum" v-model:limit="query.pageSize" :storage-key="storageKey" :auto-scroll="false" layout="total, sizes, prev, next" class="!p-0" @pagination="load" />
      <span v-if="multiple" class="text-sm" title="可跨页选择">已选 {{ selected.length }} 人</span>
      <el-button v-if="multiple && selected.length" link :disabled="busy" @click="clearSelection">清空</el-button>
    </div>
    <VirtualTable ref="tableRef" v-loading="loading" :data="users" row-key="userId" height="100%" class="min-h-0 flex-1 cursor-pointer" @selection-change="selectionChanged" @row-click="clickRow">
      <VirtualTableColumn v-if="multiple" type="selection" reserve-selection width="48" :selectable="canSelect" />
      <VirtualTableColumn label="用户" min-width="160">
        <template #default="{ row }">
          <div :title="`用户编号：${row.userId}`" class="break-all">{{ row.nickName || row.userName }}</div>
          <el-tag v-if="Number(row.userId) === 1" type="warning">超级管理员</el-tag>
          <div v-if="row.nickName && row.nickName !== row.userName" class="break-all text-sm text-[var(--el-text-color-secondary)]">{{ row.userName }}</div>
          <div v-if="row.dept?.deptName" class="text-sm text-[var(--el-text-color-secondary)]">{{ row.dept.deptName }}</div>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="联系方式" min-width="170">
        <template #default="{ row }">
          <div class="break-all">{{ row.phonenumber || '未填写手机号' }}</div>
          <div class="break-all text-sm text-[var(--el-text-color-secondary)]">{{ row.email || '未填写邮箱' }}</div>
        </template>
      </VirtualTableColumn>
      <VirtualTableColumn label="状态" width="80">
        <template #default="{ row }"><el-tag :type="String(row.status) === '0' ? 'success' : 'info'">{{ String(row.status) === '0' ? '正常' : '停用' }}</el-tag></template>
      </VirtualTableColumn>
      <VirtualTableColumn align="left" class-name="table-action-cell" v-if="!multiple" label="操作" width="80" fixed="right">
        <template #default="{ row }"><el-button type="primary" link :disabled="!canSelect(row) || loading" @click.stop="confirmSingle(row)">选择</el-button></template>
      </VirtualTableColumn>
    </VirtualTable>
    <div v-if="multiple && selected.length" class="flex max-h-[min(80px,12dvh)] flex-none flex-wrap gap-1 overflow-auto">
      <el-tag v-for="user in selected" :key="user.userId" :closable="!busy" @close="removeUser(user)">{{ user.nickName ? `${user.nickName}（${user.userName}）` : user.userName }}</el-tag>
    </div>
    <slot name="extra" />
    <div class="flex flex-none flex-wrap items-center justify-between gap-1">
      <div class="ml-auto flex flex-wrap items-center justify-end gap-1">
        <el-button :disabled="busy" class="!ml-0" @click="$emit('cancel')">关闭</el-button>
        <el-button v-if="multiple" :type="confirmType" :loading="busy" class="!ml-0" :disabled="loading || !!error || !selected.length" @click="$emit('confirm', [...selected])">{{ confirmText }}<span v-if="selected.length">（{{ selected.length }}）</span></el-button>
      </div>
    </div>
  </div>
</template>

<script setup>
import { nextTick, onBeforeUnmount, onMounted, reactive, ref } from 'vue'

import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import Pagination from '@/admin/components/Pagination/index.vue'
import { listUser } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'

const props = defineProps({
  request: { type: Function, default: listUser },
  params: { type: Object, default: () => ({}) },
  multiple: { type: Boolean, default: true },
  selectedUsers: { type: Array, default: () => [] },
  selectable: { type: Function, default: () => true },
  allowSuperAdmin: Boolean,
  storageKey: { type: String, default: 'system:user_picker' },
  confirmText: { type: String, default: '确认选择' },
  confirmType: { type: String, default: 'primary' },
  busy: Boolean,
})
const emit = defineEmits(['confirm', 'cancel'])
const tableRef = ref(null)
const users = ref([])
const selected = ref(props.selectedUsers.filter(user => props.allowSuperAdmin || Number(user.userId) !== 1))
const total = ref(0)
const loading = ref(false)
const error = ref('')
const query = reactive({ pageNum: 1, pageSize: pagePref.initPageSize(props.storageKey, 20), userName: '', phonenumber: '' })
let generation = 0
let initialSelection = true
let restoring = false

const canSelectUser = user => (props.allowSuperAdmin || Number(user.userId) !== 1) && props.selectable(user)
const canSelect = user => !props.busy && canSelectUser(user)
const selectionChanged = selection => { if (!restoring) selected.value = selection.filter(canSelectUser) }
const clearSelection = () => {
  tableRef.value?.clearSelection()
  selected.value = []
}
const removeUser = user => tableRef.value?.toggleRowSelection(user, false)
const confirmSingle = user => { if (canSelect(user) && !loading.value) emit('confirm', [user]) }
const clickRow = (user, column, event) => {
  if (props.busy || loading.value || !canSelectUser(user) || window.getSelection()?.toString()) return
  if (event.target.closest('button, a, input, label, .el-checkbox')) return
  if (props.multiple) tableRef.value.toggleRowSelection(user)
  else confirmSingle(user)
}
const load = async () => {
  const current = ++generation
  loading.value = true
  error.value = ''
  try {
    const response = await props.request({ ...props.params, ...query })
    if (current !== generation) return
    if (!response) { users.value = []; total.value = 0; error.value = '用户列表加载失败，请重试搜索'; return }
    const initial = [...selected.value]
    restoring = initialSelection
    users.value = response.data.rows
    total.value = response.data.total
    await nextTick()
    if (current !== generation) return
    if (initialSelection && props.multiple) {
      initial.forEach(user => tableRef.value.toggleRowSelection(user, true))
      selected.value = initial
    }
    initialSelection = false
    restoring = false
  } catch (caught) {
    console.error(caught)
    if (current === generation) { users.value = []; total.value = 0; error.value = '用户列表加载失败，请重试搜索' }
  } finally {
    if (current === generation) { loading.value = false; restoring = false }
  }
}
const search = () => { query.pageNum = 1; return load() }
const reset = () => { query.userName = ''; query.phonenumber = ''; return search() }
const reload = async () => { clearSelection(); return load() }
onMounted(load)
onBeforeUnmount(() => { generation++ })
defineExpose({ reload })
</script>
