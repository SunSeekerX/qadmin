using SqlSugar;

namespace QAdmin.Entities;

// 共享库多对多连接表（snake_case 列），程序管理关联（无外键依赖）

[SugarTable("sys_user_role")]
public class UserRolesRole
{
    [SugarColumn(ColumnName = "user_id")]
    public int UserUserId { get; set; }

    [SugarColumn(ColumnName = "role_id")]
    public int RoleRoleId { get; set; }
}

[SugarTable("sys_user_post")]
public class UserPostsPost
{
    [SugarColumn(ColumnName = "user_id")]
    public int UserUserId { get; set; }

    [SugarColumn(ColumnName = "post_id")]
    public int PostPostId { get; set; }
}

[SugarTable("sys_role_menu")]
public class RoleMenusMenu
{
    [SugarColumn(ColumnName = "role_id")]
    public int RoleRoleId { get; set; }

    [SugarColumn(ColumnName = "menu_id")]
    public int MenuMenuId { get; set; }
}

[SugarTable("sys_role_dept")]
public class RoleDeptsDept
{
    [SugarColumn(ColumnName = "role_id")]
    public int RoleRoleId { get; set; }

    [SugarColumn(ColumnName = "dept_id")]
    public int DeptDeptId { get; set; }
}
