<?php

namespace Tests\Unit;

use PHPUnit\Framework\TestCase;
use app\common\Tree;
use app\common\Crypto;

// 无依赖纯函数单测（不碰 DB/Redis/Webman），可在 composer install 后 `vendor/bin/phpunit` 直接跑
class CommonTest extends TestCase
{
    public function testHandleTreeBuildsParentChild(): void
    {
        $data = [
            ['id' => 1, 'parentId' => 0, 'name' => 'a'],
            ['id' => 2, 'parentId' => 1, 'name' => 'b'],
            ['id' => 3, 'parentId' => 1, 'name' => 'c'],
            ['id' => 4, 'parentId' => 2, 'name' => 'd'],
        ];
        $tree = Tree::handle($data);
        $this->assertCount(1, $tree);
        $this->assertSame(1, $tree[0]['id']);
        $this->assertCount(2, $tree[0]['children']);
        $this->assertSame(4, $tree[0]['children'][0]['children'][0]['id']);
    }

    public function testHandleTreeOrphanIsRoot(): void
    {
        // 父不存在的节点视为根
        $tree = Tree::handle([['id' => 9, 'parentId' => 999, 'name' => 'x']]);
        $this->assertCount(1, $tree);
        $this->assertSame(9, $tree[0]['id']);
        $this->assertArrayNotHasKey('children', $tree[0]);
    }

    public function testHashBcrypt(): void
    {
        $hash = Crypto::hashBcrypt('admin123');
        $this->assertStringStartsWith('$2y$', $hash);
        $this->assertTrue(Crypto::checkBcrypt('admin123', $hash));
        $this->assertFalse(Crypto::checkBcrypt('wrong', $hash));
    }

    public function testUuidLength(): void
    {
        $this->assertSame(21, strlen(Crypto::uuid()));
        $this->assertSame(12, strlen(Crypto::uuid(12)));
    }
}
