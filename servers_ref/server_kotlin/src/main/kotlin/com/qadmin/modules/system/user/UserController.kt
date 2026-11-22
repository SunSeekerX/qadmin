package com.qadmin.modules.system.user

import com.qadmin.common.AjaxResult
import com.qadmin.common.ApiException
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.DataScope
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import com.qadmin.config.AppProps
import com.qadmin.modules.common.upload.UploadValidator
import jakarta.servlet.http.HttpServletResponse
import jakarta.validation.Valid
import org.apache.poi.ss.usermodel.Workbook
import org.apache.poi.xssf.usermodel.XSSFWorkbook
import org.slf4j.LoggerFactory
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import org.springframework.web.multipart.MultipartFile
import java.io.File
import java.net.URLEncoder
import java.nio.charset.StandardCharsets
import java.time.LocalDate
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import kotlin.random.Random

// 用户管理控制器（对标 Go UserHandler、NestJS UserController）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径
@RestController
@RequestMapping("/system/user")
class UserController(
    private val userService: UserService,
    private val appProps: AppProps,
) {

    private val log = LoggerFactory.getLogger(javaClass)

    // 用户列表（数据范围针对目标用户）
    @GetMapping("/list")
    @RequiresPermissions(["system:user:query"])
    @DataScope(deptAlias = "dept", userAlias = "user")
    fun list(@ModelAttribute query: UserListQuery): Any? {
        val (rows, total) = userService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 新增/编辑弹窗：角色 + 岗位下拉
    @GetMapping("")
    @RequiresPermissions(["system:user:add", "system:user:edit"])
    fun getPostAndRole(): Any? = userService.getUserWithRolesAndPosts(0)

    // 获取个人信息
    @GetMapping("/profile")
    fun profile(): Any? = userService.getProfile(UserContext.require().userId)

    // 更改个人信息
    @PutMapping("/profile")
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.UPDATE)
    fun updateProfile(@RequestBody input: ProfileInput): Any? {
        val userId = UserContext.require().userId
        userService.updateProfile(userId, input.nickName, input.email, input.phonenumber, input.sex, null)
        return com.qadmin.common.Ok.success()
    }

    // 更改个人密码（前端以 query 传 oldPassword/newPassword）
    @PutMapping("/profile/updatePwd")
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.UPDATE, saveRequestData = false)
    fun updatePwd(@RequestBody body: Map<String, String?>): Any? {
        // 对齐 NestJS @Body：oldPassword/newPassword 从请求体取（非 query）
        userService.updateSelfPassword(UserContext.require().userId, body["oldPassword"] ?: "", body["newPassword"] ?: "")
        return com.qadmin.common.Ok.success()
    }

    // 上传头像（前端发 FormData 含 avatarfile）
    @PostMapping("/profile/avatar")
    @RepeatSubmit
    fun avatar(@RequestParam("avatarfile") file: MultipartFile?): Any? {
        if (file == null || file.isEmpty) throw ApiException("请选择头像文件")
        val url = saveAvatar(file)
        userService.updateProfile(UserContext.require().userId, null, null, null, null, url)
        return mapOf("imgUrl" to url)
    }

    // 个人分页偏好（挡位配置 + 各位置 pageSize）；须在 :userId 通配之前
    @GetMapping("/pref/pagination")
    fun paginationPref(): Any? = userService.getPaginationPref(UserContext.require().userId)

    // 保存某位置选择的 pageSize
    @PutMapping("/pref/pagination")
    fun updatePaginationPref(@Valid @RequestBody input: PaginationPrefInput): Any? {
        val key = input.key ?: throw ApiException("参数错误")
        val size = input.size ?: throw ApiException("参数错误")
        userService.setPaginationPref(UserContext.require().userId, key, size)
        return com.qadmin.common.Ok.success()
    }

    // 导出用户
    @PostMapping("/export")
    @RequiresPermissions(["system:user:export"])
    @RepeatSubmit
    @DataScope(deptAlias = "dept", userAlias = "user")
    @Log(title = "用户管理", businessType = BusinessType.EXPORT)
    @Keep
    fun export(@ModelAttribute query: UserListQuery, response: HttpServletResponse) {
        val rows = userService.listForExport(query)
        val headers = listOf("用户Id", "用户账号", "用户昵称", "手机号码", "帐号状态")
        val data = rows.map {
            listOf(
                (it["userId"] as? Int)?.toString() ?: "",
                it["userName"]?.toString() ?: "",
                it["nickName"]?.toString() ?: "",
                it["phonenumber"]?.toString() ?: "",
                it["status"]?.toString() ?: "",
            )
        }
        writeExcel(response, "user.xlsx", headers, data)
    }

    // 下载导入模板（对齐 Go：行0=字段 key 行1=中文标签，导入时按 key 校验表头，数据从行2 起）
    @PostMapping("/importTemplate")
    @RequiresPermissions(["system:user:import"])
    @RepeatSubmit
    @Keep
    fun importTemplate(response: HttpServletResponse) {
        val keys = listOf("userName", "nickName", "phonenumber", "password", "status")
        val labels = listOf("用户账号", "用户昵称", "手机号码", "密码", "帐号状态")
        writeExcel(response, "user_template.xlsx", keys, listOf(labels))
    }

    // 用户导入
    @PostMapping("/importData")
    @RequiresPermissions(["system:user:import"])
    @RepeatSubmit
    fun importData(@RequestParam("file") file: MultipartFile?): Any? {
        if (file == null || file.isEmpty) throw ApiException("请选择导入文件")
        val rows = readImportRows(file)
        val count = userService.importUsers(rows, UserContext.require().userName)
        return AjaxResult.success(null, "导入成功，共新增 $count 条")
    }

    // 用户被分配的角色 + 角色列表（带 flag）
    @GetMapping("/authRole/{userId}")
    @RequiresPermissions(["system:user:edit"])
    fun authRole(@PathVariable userId: Int): Any? = userService.getAuthRole(userId)

    // 给用户分配角色（前端以 query 传 userId/roleIds）
    @PutMapping("/authRole")
    @RequiresPermissions(["system:user:edit"])
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.GRANT)
    fun updateAuthRole(@RequestParam userId: Int, @RequestParam(required = false) roleIds: String?): Any? {
        val ids = parseIds(roleIds ?: "")
        userService.updateAuthRole(userId, ids, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 通过 id 查询用户信息（编辑弹窗）
    @GetMapping("/{userId}")
    @DataScope(deptAlias = "dept", userAlias = "user")
    @RequiresPermissions(["system:user:query"])
    fun getInfo(@PathVariable userId: Int): Any? {
        if (userId <= 0) throw ApiException("参数错误")
        return userService.getUserWithRolesAndPosts(userId)
    }

    // 新增用户
    @PostMapping("")
    @RequiresPermissions(["system:user:add"])
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody input: UserInput): Any? {
        userService.create(input, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 编辑用户
    @PutMapping("")
    @RequiresPermissions(["system:user:edit"])
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody input: UserInput): Any? {
        userService.update(input, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 删除用户（逗号分隔 id 串，软删）
    @DeleteMapping("/{userIds}")
    @RequiresPermissions(["system:user:remove"])
    @Log(title = "用户管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable userIds: String): Any? {
        userService.delete(parseIds(userIds), UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 重置密码
    @PutMapping("/resetPwd")
    @RequiresPermissions(["system:user:resetPwd"])
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.UPDATE)
    fun resetPwd(@RequestBody input: ResetPwdInput): Any? {
        val userId = input.userId ?: throw ApiException("参数错误")
        val password = input.password ?: throw ApiException("参数错误")
        userService.resetPassword(userId, password, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 改变用户状态
    @PutMapping("/changeStatus")
    @RequiresPermissions(["system:user:edit"])
    @RepeatSubmit
    @Log(title = "用户管理", businessType = BusinessType.UPDATE)
    fun changeStatus(@RequestBody input: ChangeStatusInput): Any? {
        val userId = input.userId ?: throw ApiException("参数错误")
        val status = input.status ?: throw ApiException("参数错误")
        userService.changeStatus(userId, status, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // ========== 私有 ==========

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }

    // 保存头像文件（对齐 UploadController.save；前端发的 Blob 无文件名时按 content-type 补扩展名），返回 /upload/... URL
    private fun saveAvatar(file: MultipartFile): String {
        // 扩展名/大小白名单（对齐 NestJS uploadFileFilter + UPLOAD_MAX_FILE_SIZE）：防可执行内容落到公开静态目录
        UploadValidator.check(file)
        val dateDir = LocalDate.now(ZoneOffset.UTC).format(DATE_FMT)
        val dir = File(appProps.uploadPath, dateDir)
        if (!dir.exists() && !dir.mkdirs()) throw ApiException("创建目录失败")
        val originalName = file.originalFilename?.takeIf { it.isNotBlank() } ?: "avatar"
        val mimetype = file.contentType ?: ""
        val named = if (originalName.lastIndexOf('.') < 0 && mimetype.isNotBlank()) {
            val subtype = mimetype.substringBefore(';').substringAfter('/', "").trim()
            if (subtype.isNotEmpty()) "$originalName.$subtype" else originalName
        } else {
            originalName
        }
        val unique = System.currentTimeMillis().toString() + "-" + Random.nextInt(0, 1_000_000_000)
        val storedName = "$unique-$named"
        try {
            file.transferTo(File(dir, storedName))
        } catch (e: Exception) {
            log.error("保存头像失败 name=$storedName", e)
            throw ApiException("保存文件失败")
        }
        return "/upload/$dateDir/$storedName"
    }

    // 读取导入 Excel：校验表头(行0) + 跳过提示行(行1)，从行2起解析为 ImportedUserRow
    private fun readImportRows(file: MultipartFile): List<ImportedUserRow> {
        val expected = listOf("userName", "nickName", "phonenumber", "password", "status")
        val workbook: Workbook = try {
            XSSFWorkbook(file.inputStream)
        } catch (e: Exception) {
            log.error("解析导入用户 Excel 失败", e)
            throw ApiException("文件格式错误")
        }
        try {
            val sheet = workbook.getSheetAt(0)
            if (sheet.lastRowNum < 1) throw ApiException("文件格式错误")
            val header = sheet.getRow(0) ?: throw ApiException("文件格式错误")
            for ((index, key) in expected.withIndex()) {
                val cell = header.getCell(index)
                if (cell == null || cell.toString().trim() != key) throw ApiException("文件格式错误")
            }
            val rows = mutableListOf<ImportedUserRow>()
            for (r in 2..sheet.lastRowNum) {
                val row = sheet.getRow(r) ?: continue
                val userName = cellText(row, 0)
                val nickName = cellText(row, 1)
                val phonenumber = cellText(row, 2)
                val password = cellText(row, 3)
                val status = cellText(row, 4)
                if (userName.isBlank() && nickName.isBlank() && phonenumber.isBlank() && password.isBlank() && status.isBlank()) continue
                rows.add(ImportedUserRow(userName, nickName, phonenumber, password, status))
            }
            return rows
        } finally {
            workbook.close()
        }
    }

    private fun cellText(row: org.apache.poi.ss.usermodel.Row, index: Int): String =
        row.getCell(index)?.toString()?.trim() ?: ""

    // 简单 POI 导出：表头 + 行数据 → xlsx 写入响应流
    private fun writeExcel(response: HttpServletResponse, fileName: String, headers: List<String>, rows: List<List<String>>) {
        response.contentType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
        val encoded = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20")
        response.setHeader("Content-Disposition", "attachment; filename=\"$fileName\"; filename*=UTF-8''$encoded")
        val workbook: Workbook = XSSFWorkbook()
        try {
            val sheet = workbook.createSheet("Sheet1")
            val headerRow = sheet.createRow(0)
            headers.forEachIndexed { i, h -> headerRow.createCell(i).setCellValue(h) }
            rows.forEachIndexed { r, row ->
                val excelRow = sheet.createRow(r + 1)
                row.forEachIndexed { c, value -> excelRow.createCell(c).setCellValue(value) }
            }
            workbook.write(response.outputStream)
            response.outputStream.flush()
        } finally {
            workbook.close()
        }
    }

    companion object {
        private val DATE_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd")
    }
}
