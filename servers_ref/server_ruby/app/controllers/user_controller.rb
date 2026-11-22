# 用户管理控制器（薄壳）。端点/权限串逐字对齐 NestJS UserController
require 'securerandom'

class UserController < ApplicationController
  before_action :authenticate!

  # GET system/user/list —— 数据范围针对目标用户。
  def list
    require_permissions!('system:user:query')
    scope_sql = data_scope_sql(dept_alias: 'sys_dept', user_alias: 'sys_user')
    offset, limit = pagination
    rows, total = UserService.list(
      user_name: params[:userName], phonenumber: params[:phonenumber], status: params[:status],
      dept_id: params[:deptId], begin_time: params.dig(:params, :beginTime), end_time: params.dig(:params, :endTime),
      data_scope_sql: scope_sql, offset: offset, limit: limit
    )
    render_page(rows, total)
  end

  # GET system/user —— 新增表单选项（岗位 + 角色）
  def options
    require_permissions!(%w[system:user:add system:user:edit])
    render_data({ posts: PostService.list_all, roles: UserService.list_all_roles })
  end

  # GET system/user/pref/pagination —— 个人分页偏好（挡位配置 + 各位置选择），登录即可访问
  # 须声明在 :userId 通配路由之前（路由层保证）
  def pagination_pref
    config_value = ConfigService.lazy_find_by_config_key('pagination_page_sizes_admin')
    render_data({
                  pageSizes: UiPrefService.parse_page_sizes(config_value),
                  pagination: UiPrefService.get_pagination(current_user_id)
                })
  end

  # PUT system/user/pref/pagination —— 保存个人某位置选择的 pageSize
  def update_pagination_pref
    validate! do |v|
      v.object_body!
      v.required(:key, allow_blank: false); v.string(:key); v.length(:key, max: 100)
      v.required(:size); v.int(:size, min: 1, max: 1000)
    end
    UiPrefService.set_pagination(current_user_id, params[:key].to_s, params[:size].to_i)
    render_ok
  end

  # GET system/user/profile —— 个人中心信息（user + postGroup + roleGroup），登录即可访问
  def profile
    user = TenantContext.run_ignore { UserService.user_all_info(current_user_id) }
    post_group = user ? user['posts'].map { |p| p['postName'] }.join('、') : ''
    role_group = user ? user['roles'].map { |r| r['roleName'] }.join('、') : ''
    render_data({ user: user, postGroup: post_group, roleGroup: role_group })
  end

  # PUT system/user/profile —— 更新个人信息（昵称/手机/邮箱/性别）
  def update_profile
    UserService.update_profile(current_user_id, params.permit(:nickName, :phonenumber, :email, :sex).to_h)
    render_ok
  end

  # PUT system/user/profile/updatePwd —— 更新本人密码（校验旧密码，置版本号强制重登）
  def update_pwd
    UserService.update_self_pwd(current_user_id, params[:oldPassword].to_s, params[:newPassword].to_s)
    render_ok
  end

  # POST system/user/profile/avatar —— 上传头像（本地落盘，回写 avatar 字段）
  def avatar
    guard_upload_size!
    file = read_avatar(params[:avatarfile])
    url = save_avatar(file)
    UserService.update_profile(current_user_id, { 'avatar' => url })
    render_data({ imgUrl: url })
  end

  # GET system/user/:userId —— 用户详情
  def show
    require_permissions!('system:user:query')
    scope_sql = data_scope_sql(dept_alias: 'sys_dept', user_alias: 'sys_user')
    user = UserService.user_all_info(params[:userId], data_scope_sql: scope_sql)
    user['deptId'] = user['dept'] ? user['dept']['deptId'] : nil if user
    render_data({
                  user: user,
                  postIds: user ? user['posts'].map { |p| p['postId'] } : [],
                  roleIds: user ? user['roles'].map { |r| r['roleId'] } : [],
                  posts: PostService.list_all,
                  roles: UserService.list_all_roles
                })
  end

  # POST system/user —— 新增用户
  def create
    require_permissions!('system:user:add')
    validate! do |v|
      v.object_body!
      v.required(:userName); v.string(:userName)
      v.required(:nickName); v.string(:nickName)
      v.required(:password); v.string(:password)
      v.required(:status); v.string(:status)
      v.number(:deptId)
      v.required(:postIds); v.array(:postIds)
      v.required(:roleIds); v.array(:roleIds)
    end
    raise ApiException.new('该用户名已存在，请更换') if UserService.find_one_by_user_name_state(params[:userName])

    UserService.add_user(user_params, current_user_name)
    render_ok
  end

  # PUT system/user —— 编辑用户
  def update
    require_permissions!('system:user:edit')
    UserService.update_user(user_params, current_user_name)
    render_ok
  end

  # DELETE system/user/:userIds —— 删除用户（逗号分隔）
  def destroy
    require_permissions!('system:user:remove')
    UserService.delete(params[:userIds].to_s.split(','), current_user_name)
    render_ok
  end

  # PUT system/user/resetPwd —— 重置密码
  def reset_pwd
    require_permissions!('system:user:resetPwd')
    UserService.reset_pwd(params[:userId], params[:password].to_s, current_user_name)
    render_ok
  end

  # GET system/user/authRole/:userId —— 用户被分配角色 + 全部角色
  def auth_role
    require_permissions!('system:user:edit')
    render_data(UserService.auth_role(params[:userId]))
  end

  # PUT system/user/authRole —— 分配角色
  def update_auth_role
    require_permissions!('system:user:edit')
    role_id_arr = params[:roleIds].to_s.split(',').map(&:to_i)
    UserService.update_auth_role(params[:userId], role_id_arr, current_user_name)
    render_ok
  end

  # PUT system/user/changeStatus —— 改变状态
  def change_status
    require_permissions!('system:user:edit')
    UserService.change_status(params[:userId], params[:status].to_s, current_user_name)
    render_ok
  end

  private

  def user_params
    params.permit(
      :userId, :userName, :nickName, :userType, :email, :phonenumber, :sex, :avatar,
      :password, :status, :remark, :deptId, :allowMultiSession,
      postIds: [], roleIds: []
    ).to_h
  end

  # 校验头像上传文件（白名单 + 大小），复用 FileController 常量
  def read_avatar(uploaded)
    raise ApiException.new('未接收到上传文件') if uploaded.nil? || !uploaded.respond_to?(:original_filename)

    name = uploaded.original_filename.to_s
    dot = name.rindex('.')
    ext = dot.nil? || dot.zero? ? '' : name[(dot + 1)..].downcase
    raise ApiException.new("不支持的上传文件类型: #{ext.empty? ? '无扩展名' : ".#{ext}"}") unless FileController::UPLOAD_ALLOWED_EXTS.include?(ext)

    # 先按 tempfile 大小卡（uploaded.size 不读进内存），通过后再 read 内容落盘
    raise ApiException.new('上传文件超过大小限制（20MB）') if uploaded.size > FileController::UPLOAD_MAX_FILE_SIZE

    { name: name, content: uploaded.read, mime: uploaded.content_type.to_s }
  end

  # 落盘到 upload_path，按 日期/UUID 生成 key，返回 /upload 路径
  def save_avatar(file)
    storage_path = "#{Time.now.utc.strftime('%Y/%m/%d')}/#{SecureRandom.uuid}#{File.extname(file[:name])}"
    FileStorage::LocalStorage.new('basePath' => Env.upload_path, 'domain' => '/upload')
                             .upload(storage_path, file[:content], file[:mime])
  end
end
