<?php

namespace app\modules\tool\gen;

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）。逐行对齐 gen_utils.ts
class GenUtils
{
    // 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
    public const BASE_COLUMNS = ['create_time', 'update_time', 'create_by', 'update_by', 'remark', 'del_flag', 'tenant_id'];

    // 导入表名时尝试剥离的前缀（顺序敏感，先匹配先用）
    private const STRIP_PREFIXES = ['sys_', 'biz_', 'infra_', 'gen_', 't_'];

    // 是否基类列
    public static function isBaseColumn(string $columnName): bool
    {
        return in_array($columnName, self::BASE_COLUMNS, true);
    }

    // 剥离表前缀
    public static function stripTablePrefix(string $tableName): string
    {
        foreach (self::STRIP_PREFIXES as $prefix) {
            if (str_starts_with($tableName, $prefix)) {
                return substr($tableName, strlen($prefix));
            }
        }
        return $tableName;
    }

    // snake_case → camelCase（仅大写 _ 后的小写/数字，对齐 JS /_([a-z0-9])/g）
    public static function toCamelCase(string $str): string
    {
        return preg_replace_callback('/_([a-z0-9])/', fn ($m) => strtoupper($m[1]), $str);
    }

    // snake_case → PascalCase
    public static function toPascalCase(string $str): string
    {
        $camel = self::toCamelCase($str);
        return $camel === '' ? '' : strtoupper(substr($camel, 0, 1)) . substr($camel, 1);
    }

    // MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
    public static function mysqlToJavaType(string $columnType): string
    {
        $type = strtolower($columnType);
        if (str_starts_with($type, 'bigint')) return 'Long';
        if (str_starts_with($type, 'int') || str_starts_with($type, 'tinyint') || str_starts_with($type, 'smallint') || str_starts_with($type, 'mediumint')) return 'Integer';
        if (str_starts_with($type, 'decimal') || str_starts_with($type, 'numeric')) return 'BigDecimal';
        if (str_starts_with($type, 'float') || str_starts_with($type, 'double')) return 'Double';
        if (str_starts_with($type, 'bit') || str_starts_with($type, 'bool')) return 'Boolean';
        if (str_starts_with($type, 'date') || str_starts_with($type, 'time') || str_starts_with($type, 'timestamp') || str_starts_with($type, 'year')) return 'Date';
        return 'String';
    }

    // Java 类型 → TypeScript 类型
    public static function javaToTsType(string $javaType): string
    {
        if ($javaType === 'Long' || $javaType === 'Integer' || $javaType === 'Double' || $javaType === 'BigDecimal') return 'number';
        if ($javaType === 'Boolean') return 'boolean';
        if ($javaType === 'Date') return 'Date';
        return 'string';
    }

    // 解析 varchar(64) → 64，无则 null
    public static function parseColumnLength(string $columnType): ?int
    {
        if (!preg_match('/\((\d+)\)/', $columnType, $m)) return null;
        return (int) $m[1];
    }

    // 按列名 + Java 类型推断前端展示控件类型（name 已小写）
    public static function inferHtmlType(string $columnName, string $javaType, bool $isText): string
    {
        $name = strtolower($columnName);
        if (preg_match('/(image|avatar|photo|cover|icon)/', $name)) return 'imageUpload';
        if (preg_match('/(file|attachment)/', $name)) return 'fileUpload';
        if ($isText || preg_match('/(content|detail|description|remark|intro)/', $name)) return 'textarea';
        if ($javaType === 'Date') return 'datetime';
        if (preg_match('/(type|status|sex|gender|state|level|flag)$/', $name) || str_starts_with($name, 'is_')) return 'select';
        return 'input';
    }

    // 是否文本大字段
    public static function isTextType(string $columnType): bool
    {
        return (bool) preg_match('/text|json|blob/i', $columnType);
    }
}
