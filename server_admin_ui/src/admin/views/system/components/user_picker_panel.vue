<template>
  <div class="flex h-full min-h-0 flex-1 flex-col gap-2">
    <AdminFilterBar :disabled="busy" @submit="search">
      <el-input
        v-model="query.userName"
        class="!w-[185px] max-w-full"
        placeholder="搜索登录账号"
        aria-label="登录账号"
        clearable
        :disabled="busy"
        @keyup.enter="search"
        @clear="search"
      />
      <el-input
        v-model="query.phonenumber"
        class="!w-[185px] max-w-full"
        placeholder="搜索手机号"
        aria-label="手机号"
        clearable
        :disabled="busy"
        @keyup.enter="search"
        @clear="search"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading" :disabled="busy">搜索</el-button>
        <el-button :disabled="busy" @click="reset">重置</el-button>
        <el-button :loading="loading" :disabled="busy" @click="load">刷新</el-button>
      </template>
    </AdminFilterBar>

    <el-alert v-if="error" :title="error" type="error" :closable="false" class="flex-none" />

    <Pagination
      v-if="total > 0"
      :total="total"
      v-model:page="query.pageNum"
      v-model:limit="query.pageSize"
      :storage-key="storageKey"
      :auto-scroll="false"
      layout="total, sizes, prev, pager, next"
      class="flex-none !p-0"
      @pagination="load"
    />

    <div class="min-h-0 flex-1">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        :data="users"
        row-key="userId"
        height="100%"
        class="cursor-pointer"
        @selection-change="selectionChanged"
        @row-click="clickRow"
      >
        <VirtualTableColumn v-if="multiple" type="selection" reserve-selection width="48" :selectable="canSelect" />
        <VirtualTableColumn label="用户账号 / 昵称" min-width="200">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <div class="flex flex-wrap items-center gap-1.5 min-w-0">
                <CopyText :value="row.nickName || row.userName" class="font-medium text-[var(--el-text-color-primary)]" />
                <CopyText :value="`#${row.userId}`" :copy-value="row.userId" class="font-mono tabular-nums text-[var(--el-text-color-secondary)]" />
                <AdminStatusDot v-if="Number(row.userId) === 1" type="warning" label="超级管理员" />
              </div>
              <CopyText v-if="row.nickName && row.nickName !== row.userName" :value="row.userName" class="font-mono text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="部门" min-width="140">
          <template #default="{ row }">
            <CopyText :value="row.dept?.deptName" placeholder="未分配部门" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="联系方式" min-width="200">
          <template #default="{ row }">
            <div class="flex flex-col items-start gap-0.5 min-w-0 py-0.5">
              <CopyText :value="row.phonenumber" placeholder="未填写手机号" class="font-mono tabular-nums" />
              <CopyText :value="row.email" placeholder="未填写邮箱" class="text-[var(--el-text-color-secondary)]" />
            </div>
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" width="96">
          <template #default="{ row }">
            <AdminStatusDot
              :type="String(row.status) === '0' ? 'success' : 'info'"
              :label="String(row.status) === '0' ? '正常' : '停用'"
              :pulse="String(row.status) === '0'"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn v-if="!multiple" class-name="table-action-cell" align="left" label="操作" width="110" fixed="right">
          <template #default="{ row }">
            <div class="table-action-row">
              <button
                type="button"
                :class="btn({ plain: true, type: 'primary', disabled: !canSelect(row) || loading })"
                :disabled="!canSelect(row) || loading"
                @click.stop="confirmSingle(row)"
              >选择</button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <div v-if="multiple && selected.length" class="flex max-h-[min(80px,12dvh)] flex-none flex-wrap gap-1.5 overflow-auto">
      <el-tag v-for="user in selected" :key="user.userId" :closable="!busy" @close="removeUser(user)">{{ user.nickName ? `${user.nickName}（${user.userName}）` : user.userName }}</el-tag>
    </div>

    <slot name="extra" />

    <div class="flex flex-none flex-wrap items-center justify-between gap-2 border-0 border-t border-solid border-[var(--el-border-color-lighter)] pt-2 [&_.el-button+_.el-button]:!ml-0">
      <div v-if="multiple" class="flex flex-wrap items-center gap-2">
        <span class="tabular-nums text-[var(--el-text-color-secondary)]" title="可跨页选择">已选 {{ selected.length }} 人</span>
        <el-button link :disabled="busy || !selected.length" @click="clearSelection">清空</el-button>
      </div>
      <div class="ml-auto flex flex-wrap items-center justify-end gap-2">
        <el-button :disabled="busy" @click="$emit('cancel')">关闭</el-button>
        <el-button
          v-if="multiple"
          :type="confirmType"
          :loading="busy"
          :disabled="loading || !!error || !selected.length"
          @click="$emit('confirm', [...selected])"
        >{{ confirmText }}<span v-if="selected.length">（{{ selected.length }}）</span></el-button>
      </div>
    </div>
  </div>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, reactive, ref } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import AdminStatusDot from '@/admin/components/admin_status_dot.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import Pagination from '@/admin/components/Pagination/index.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import { listUser } from '@/admin/libs/http_api.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'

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

const appStore = useAppStore()
const { btn } = useTablePopper(computed(() => appStore.size))

const tableRef = ref(null)
const users = ref([])
const selected = ref(props.selectedUsers.filter((user) => props.allowSuperAdmin || Number(user.userId) !== 1))
const total = ref(0)
const loading = ref(false)
const error = ref('')
const query = reactive({ pageNum: 1, pageSize: pagePref.initPageSize(props.storageKey, 20), userName: '', phonenumber: '' })
let generation = 0
let initialSelection = true
let restoring = false

const canSelectUser = (user) => (props.allowSuperAdmin || Number(user.userId) !== 1) && props.selectable(user)
const canSelect = (user) => !props.busy && !loading.value && canSelectUser(user)
const selectionChanged = (selection) => { if (!restoring) selected.value = selection.filter(canSelectUser) }
const clearSelection = () => {
  tableRef.value?.clearSelection()
  selected.value = []
}
const removeUser = (user) => tableRef.value?.toggleRowSelection(user, false)
const confirmSingle = (user) => { if (canSelect(user) && !loading.value) emit('confirm', [user]) }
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
      initial.forEach((user) => tableRef.value.toggleRowSelection(user, true))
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
