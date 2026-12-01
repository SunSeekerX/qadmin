<template>
  <div class="app-container relative md:h-[calc(100dvh_-_var(--admin-header-height))] md:min-h-0 flex flex-col gap-2">
    <TimeColumnProbe v-model="timeColumnWidth" />

    <AdminFilterBar
      :quick-options="statusQuickOptions"
      :quick-value="queryParams.status ?? ''"
      quick-label="状态"
      :disabled="loading"
      @quick-change="handleStatusQuickChange"
      @submit="handleQuery"
    >
      <el-input
        v-model="queryParams.postCode"
        placeholder="岗位编码"
        aria-label="岗位编码"
        clearable
        class="!w-[180px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />
      <el-input
        v-model="queryParams.postName"
        placeholder="岗位名称"
        aria-label="岗位名称"
        clearable
        class="!w-[180px] max-w-full"
        @keyup.enter="handleQuery"
        @clear="handleQuery"
      />

      <template #actions>
        <el-button type="primary" icon="Search" native-type="submit" :loading="loading">搜索</el-button>
        <el-button icon="Refresh" :disabled="loading" @click="resetQuery">重置</el-button>
        <el-button :loading="loading" @click="getList">刷新</el-button>
        <template v-if="hasPermiOr(['system:post:add', 'system:post:export'])">
          <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
          <el-button v-if="hasPermiOr(['system:post:add'])" type="primary" plain icon="Plus" @click="handleAdd">新增</el-button>
          <el-button v-if="hasPermiOr(['system:post:export'])" type="warning" plain icon="Download" :loading="exportLoading" @click="handleExport">导出</el-button>
        </template>
      </template>
    </AdminFilterBar>

    <!-- 常驻批量操作栏 -->
    <div class="shrink-0 flex flex-wrap items-center gap-2 rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-blank)] px-3 py-1.5 [&_.el-button+_.el-button]:!ml-0">
      <span class="tabular-nums text-[var(--el-text-color-secondary)]">已选 {{ ids.length }} 项</span>
      <el-button link :disabled="!ids.length || loading" @click="clearSelection">清空</el-button>
      <span class="h-4 w-px bg-[var(--el-border-color)] mx-0.5" aria-hidden="true" />
      <el-button
        v-if="hasPermiOr(['system:post:edit'])"
        type="success"
        plain
        icon="Edit"
        :disabled="single || loading"
        @click="handleUpdate()"
      >修改</el-button>
      <el-popconfirm v-if="hasPermiOr(['system:post:remove'])" :title="`是否确认删除岗位编号为&quot;${ids}&quot;的数据项？`" width="320" @confirm="handleDelete()">
        <template #reference>
          <el-button type="danger" plain icon="Delete" :disabled="multiple || loading">删除</el-button>
        </template>
      </el-popconfirm>
    </div>

    <pagination
      v-show="total > 0"
      class="shrink-0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="system:post"
      :auto-scroll="false"
      @pagination="getList"
    />

    <div class="md:flex-1 md:min-h-0">
      <VirtualTable
        ref="tableRef"
        v-loading="loading"
        row-key="postId"
        :data="postList"
        :height="isMobile ? '80dvh' : '100%'"
        @selection-change="handleSelectionChange"
      >
        <VirtualTableColumn type="selection" width="48" align="center" />
        <VirtualTableColumn label="岗位编号" align="center" prop="postId" width="96">
          <template #default="{ row }">
            <CopyText :value="row.postId" class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="岗位编码" prop="postCode" min-width="175">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="postCode"
              label="岗位编码"
              mono
              required
              :disabled="!canEditPost()"
              :save="(value) => savePostField(row, { postCode: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="岗位名称" prop="postName" min-width="185">
          <template #default="{ row }">
            <InlineText
              :row="row"
              field="postName"
              label="岗位名称"
              text-class="font-medium text-[var(--el-text-color-primary)]"
              required
              :disabled="!canEditPost()"
              :save="(value) => savePostField(row, { postName: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn prop="postSort" label="岗位排序" width="124">
          <template #default="{ row }">
            <InlineNumber
              :row="row"
              field="postSort"
              label="岗位排序"
              :min="0"
              :disabled="!canEditPost()"
              :save="(value) => savePostField(row, { postSort: value })"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="状态" align="center" prop="status" width="88">
          <template #default="{ row }">
            <el-switch
              :model-value="String(row.status)"
              active-value="0"
              inactive-value="1"
              :disabled="!canEditPost()"
              :loading="!!statusSaving[row.postId]"
              aria-label="状态"
              @click.stop
              @change="(value) => handleStatusChange(row, value)"
            />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="创建时间" align="center" prop="createTime" :width="timeColumnWidth">
          <template #default="scope">
            <CopyText :value="scope.row.createTime ? formatDateTime(scope.row.createTime) : ''" :copy-value="scope.row.createTime" nowrap class="font-mono tabular-nums" />
          </template>
        </VirtualTableColumn>
        <VirtualTableColumn label="操作" align="left" class-name="small-padding fixed-width table-action-cell" :fixed="isMobile ? false : 'right'" min-width="170">
          <template #default="scope">
            <div class="table-action-row" @click="onActionClick($event, scope.row)">
              <button v-if="hasPermiOr(['system:post:edit'])" type="button" :class="btn({ plain: true, type: 'primary' })" data-act="edit"><el-icon><Edit /></el-icon><span>修改</span></button>
              <button v-if="hasPermiOr(['system:post:remove'])" type="button" :class="btn({ plain: true, type: 'danger' })" data-act="delete"><el-icon><Delete /></el-icon><span>删除</span></button>
            </div>
          </template>
        </VirtualTableColumn>
      </VirtualTable>
    </div>

    <!-- 添加或修改岗位对话框 -->
    <el-dialog
      :title="title"
      v-model="open"
      width="min(720px, calc(100vw - 24px))"
      align-center
      append-to-body
      :close-on-click-modal="false"
      :close-on-press-escape="!submitting"
      :show-close="!submitting"
    >
      <el-form ref="postRef" :model="form" :rules="rules" :disabled="submitting" label-position="top">
        <div class="admin-form-grid">
          <el-form-item label="岗位名称" prop="postName">
            <el-input v-model="form.postName" placeholder="请输入岗位名称" />
          </el-form-item>
          <el-form-item label="岗位编码" prop="postCode">
            <el-input v-model="form.postCode" placeholder="请输入编码名称" />
          </el-form-item>
          <el-form-item label="岗位顺序" prop="postSort">
            <el-input-number v-model="form.postSort" controls-position="right" :min="0" class="!w-[180px]" />
          </el-form-item>
          <el-form-item label="岗位状态" prop="status">
            <el-switch v-model="form.status" active-value="0" inactive-value="1" active-text="正常" inactive-text="停用" />
          </el-form-item>
          <el-form-item label="备注" prop="remark" class="admin-form-span-2">
            <el-input v-model="form.remark" type="textarea" :rows="2" placeholder="请输入内容" />
          </el-form-item>
        </div>
      </el-form>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" :loading="submitting" @click="submitForm">确 定</el-button>
          <el-button :disabled="submitting" @click="cancel">取 消</el-button>
        </div>
      </template>
    </el-dialog>

    <!-- 整表共用的 1 个 tooltip + 1 个 popconfirm。必须在 v-for 之外只挂一份 -->
    <TablePopperHost />
  </div>
</template>

<script setup name="Post">
import { computed, getCurrentInstance, onBeforeUnmount, reactive, ref, toRefs } from 'vue'

import AdminFilterBar from '@/admin/components/admin_filter_bar.vue'
import CopyText from '@/admin/components/CopyText/index.vue'
import InlineNumber from '@/admin/components/inline_number.vue'
import InlineText from '@/admin/components/inline_text.vue'
import { queueEntitySave } from '@/admin/libs/entity_save_queue.js'
import TablePopperHost from '@/admin/components/table_popper_host.vue'
import TimeColumnProbe from '@/admin/components/time_column_probe.vue'
import VirtualTable from '@/admin/components/virtual_table.vue'
import VirtualTableColumn from '@/admin/components/virtual_table_column.vue'
import * as post from '@/admin/libs/http_api.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import { hasPermiOr } from '@/admin/libs/permission.js'
import { useTablePopper } from '@/admin/libs/table_popper.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTime } from '@/shared/libs/lib.js'

const canEditPost = () => hasPermiOr(['system:post:edit'])
const statusSaving = reactive({})

const savePostField = (row, patch) => queueEntitySave(`system:post:${row.postId}`, async (assertContext) => {
  const res = await post.getPost(row.postId)
  assertContext()
  if (!res?.data) return false
  return post.updatePost({ ...res.data, ...patch })
})

const handleStatusChange = async (row, nextStatus) => {
  if (!canEditPost() || statusSaving[row.postId]) return
  statusSaving[row.postId] = true
  try {
    const res = await savePostField(row, { status: nextStatus })
    if (!res || (res.code !== undefined && res.code !== 200)) return
    row.status = nextStatus
    modal.msgSuccess('已保存')
  } finally {
    statusSaving[row.postId] = false
  }
}

const { proxy } = getCurrentInstance()

const tableRef = ref(null)
const timeColumnWidth = ref(220)
const appStore = useAppStore()
const isMobile = computed(() => appStore.device === 'mobile')

const statusQuickOptions = [
  { label: '全部', value: '' },
  { label: '正常', value: '0', dot: 'success' },
  { label: '停用', value: '1', dot: 'warning' },
]

// 纯 HTML 按钮的 class + 整格事件委托，机制见 libs/table_popper.js
const { btn, openConfirm, resetConfirm } = useTablePopper(computed(() => appStore.size))

const actionHandlers = {
  edit: (row) => handleUpdate(row),
  delete: (row, el) => openConfirm(el, `是否确认删除岗位编号为"${row.postId}"的数据项？`, () => handleDelete(row), { width: 320 }),
}

const onActionClick = (event, row) => {
  const actEl = event.target.closest('[data-act]')
  if (!actEl || actEl.classList.contains('is-disabled')) return
  actionHandlers[actEl.dataset.act]?.(row, actEl)
}

const postList = ref([])
const open = ref(false)
const loading = ref(true)
const submitting = ref(false)
const ids = ref([])
const single = ref(true)
const multiple = ref(true)
const total = ref(0)
const title = ref('')

const data = reactive({
  form: {},
  queryParams: {
    pageNum: 1,
    pageSize: pagePref.initPageSize('system:post', 10),
    postCode: undefined,
    postName: undefined,
    status: undefined,
  },
  rules: {
    postName: [{ required: true, message: '岗位名称不能为空', trigger: 'blur' }],
    postCode: [{ required: true, message: '岗位编码不能为空', trigger: 'blur' }],
    postSort: [{ required: true, message: '岗位顺序不能为空', trigger: 'blur' }],
  },
})

const { queryParams, form, rules } = toRefs(data)

const getList = async () => {
  loading.value = true
  const response = await post.listPost(queryParams.value)
  loading.value = false
  if (!response) return
  resetConfirm()
  postList.value = response.data.rows
  total.value = response.data.total
}

const cancel = () => {
  open.value = false
  reset()
}

const reset = () => {
  form.value = {
    postId: undefined,
    postCode: undefined,
    postName: undefined,
    postSort: 0,
    status: '0',
    remark: undefined,
  }
  proxy.resetForm('postRef')
}

const handleStatusQuickChange = (value) => {
  queryParams.value.status = value === '' ? undefined : value
  handleQuery()
}

const handleQuery = () => {
  queryParams.value.pageNum = 1
  getList()
}

const resetQuery = () => {
  queryParams.value.postCode = undefined
  queryParams.value.postName = undefined
  queryParams.value.status = undefined
  handleQuery()
}

const handleSelectionChange = (selection) => {
  ids.value = selection.map((item) => item.postId)
  single.value = selection.length !== 1
  multiple.value = !selection.length
}

const clearSelection = () => {
  tableRef.value?.clearSelection()
  ids.value = []
  single.value = true
  multiple.value = true
}

const handleAdd = () => {
  reset()
  open.value = true
  title.value = '添加岗位'
}

const handleUpdate = async (row) => {
  reset()
  const postId = row?.postId ?? ids.value[0]
  if (postId == null) return
  const response = await post.getPost(postId)
  if (!response) return
  form.value = response.data
  open.value = true
  title.value = '修改岗位'
}

const submitForm = () => {
  proxy.$refs.postRef.validate(async (valid) => {
    if (!valid || submitting.value) return
    submitting.value = true
    try {
      if (form.value.postId != undefined) {
        const res = await post.updatePost(form.value)
        if (!res) return
        modal.msgSuccess('修改成功')
      } else {
        const res = await post.addPost(form.value)
        if (!res) return
        modal.msgSuccess('新增成功')
      }
      open.value = false
      getList()
    } finally {
      submitting.value = false
    }
  })
}

const handleDelete = async (row) => {
  const postIds = row?.postId ?? ids.value
  const res = await post.delPost(postIds)
  if (!res) return
  clearSelection()
  getList()
  modal.msgSuccess('删除成功')
}

const exportLoading = ref(false)
const handleExport = () => {
  exportLoading.value = true
  proxy
    .download(
      'system/post/export',
      {
        ...queryParams.value,
      },
      `post_${new Date().getTime()}.xlsx`,
    )
    .finally(() => {
      exportLoading.value = false
    })
}

onBeforeUnmount(resetConfirm)
getList()
</script>
