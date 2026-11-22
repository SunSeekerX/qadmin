/*!40101 SET @OLD_CHARACTER_SET_CLIENT=@@CHARACTER_SET_CLIENT */;
/*!40101 SET @OLD_CHARACTER_SET_RESULTS=@@CHARACTER_SET_RESULTS */;
/*!40101 SET @OLD_COLLATION_CONNECTION=@@COLLATION_CONNECTION */;
/*!50503 SET NAMES utf8mb4 */;
/*!40103 SET @OLD_TIME_ZONE=@@TIME_ZONE */;
/*!40103 SET TIME_ZONE='+00:00' */;
/*!40014 SET @OLD_UNIQUE_CHECKS=@@UNIQUE_CHECKS, UNIQUE_CHECKS=0 */;
/*!40014 SET @OLD_FOREIGN_KEY_CHECKS=@@FOREIGN_KEY_CHECKS, FOREIGN_KEY_CHECKS=0 */;
/*!40101 SET @OLD_SQL_MODE=@@SQL_MODE, SQL_MODE='NO_AUTO_VALUE_ON_ZERO' */;
/*!40111 SET @OLD_SQL_NOTES=@@SQL_NOTES, SQL_NOTES=0 */;

--
-- Table structure for table `api_access_log`
--

DROP TABLE IF EXISTS `api_access_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `api_access_log` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '日志编号',
  `user_id` int NOT NULL DEFAULT '0' COMMENT '用户编号',
  `request_method` varchar(16) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '请求方法',
  `request_url` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '请求地址',
  `request_params` text COLLATE utf8mb4_unicode_ci COMMENT '请求参数',
  `user_ip` varchar(50) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '用户 IP',
  `user_agent` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '浏览器 UA',
  `status` int NOT NULL DEFAULT '0' COMMENT 'HTTP 状态码',
  `result_code` int NOT NULL DEFAULT '0' COMMENT '业务结果码',
  `result_msg` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '业务结果信息',
  `duration` int NOT NULL DEFAULT '0' COMMENT '耗时(ms)',
  `create_time` datetime NOT NULL COMMENT '创建时间',
  PRIMARY KEY (`id`),
  KEY `idx_create_time` (`create_time`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `api_access_log`
--

LOCK TABLES `api_access_log` WRITE;
/*!40000 ALTER TABLE `api_access_log` DISABLE KEYS */;
/*!40000 ALTER TABLE `api_access_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `api_error_log`
--

DROP TABLE IF EXISTS `api_error_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `api_error_log` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '日志编号',
  `user_id` int NOT NULL DEFAULT '0' COMMENT '用户编号',
  `request_method` varchar(16) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '请求方法',
  `request_url` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '请求地址',
  `request_params` text COLLATE utf8mb4_unicode_ci COMMENT '请求参数',
  `user_ip` varchar(50) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '用户 IP',
  `user_agent` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '浏览器 UA',
  `exception_name` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '异常类名',
  `exception_message` text COLLATE utf8mb4_unicode_ci COMMENT '异常消息',
  `exception_stack_trace` longtext COLLATE utf8mb4_unicode_ci COMMENT '异常堆栈',
  `process_status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '处理状态（0未处理 1已处理 2已忽略）',
  `create_time` datetime NOT NULL COMMENT '创建时间',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `api_error_log`
--

LOCK TABLES `api_error_log` WRITE;
/*!40000 ALTER TABLE `api_error_log` DISABLE KEYS */;
/*!40000 ALTER TABLE `api_error_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_isay`
--

DROP TABLE IF EXISTS `biz_isay`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_isay` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '主键ID',
  `content` text NOT NULL COMMENT '内容(Markdown)',
  `status` char(1) NOT NULL DEFAULT '0' COMMENT '状态（0发布 1隐藏）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_isay`
--

LOCK TABLES `biz_isay` WRITE;
/*!40000 ALTER TABLE `biz_isay` DISABLE KEYS */;
INSERT INTO `biz_isay` VALUES (1,'君不见黄河之水天上来，奔流到海不复回。\n君不见高堂明镜悲白发，朝如青丝暮成雪。\n\n—— 李白《将进酒》','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(2,'To be, or not to be, that is the question:\nWhether \'tis nobler in the mind to suffer\nThe slings and arrows of outrageous fortune,\nOr to take arms against a sea of troubles.\n\n—— William Shakespeare, *Hamlet*','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(3,'古池や 蛙飛び込む 水の音\n\n—— 松尾芭蕉','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(4,'On ne voit bien qu\'avec le cœur. L\'essentiel est invisible pour les yeux.\n\n只有用心才能看清，本质的东西用眼睛是看不见的。\n\n—— Antoine de Saint-Exupéry, *Le Petit Prince*','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(5,'Puedo escribir los versos más tristes esta noche.\nEscribir, por ejemplo: \"La noche está estrellada,\ny tiritan, azules, los astros, a lo lejos.\"\n\n今夜我可以写下最悲伤的诗行。\n\n—— Pablo Neruda, *Veinte poemas de amor*','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(6,'Wer reitet so spät durch Nacht und Wind?\nEs ist der Vater mit seinem Kind.\n\n谁在深夜风中策马疾驰？是父亲带着他的孩子。\n\n—— Goethe, *Erlkönig*','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(7,'Я помню чудное мгновенье:\nПередо мной явилась ты,\nКак мимолётное виденье,\nКак гений чистой красоты.\n\n我记得那美妙的瞬间：你出现在我的面前。\n\n—— Александр Пушкин','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(8,'나 보기가 역겨워 가실 때에는\n말없이 고이 보내 드리오리다.\n\n你若嫌弃我而离去，我将默默送你远行。\n\n—— 김소월《진달래꽃》','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(9,'After all, tomorrow is another day.\n\n毕竟，明天又是新的一天。\n\n—— *Gone with the Wind*','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(10,'落霞与孤鹜齐飞，秋水共长天一色。\n\n—— 王勃《滕王阁序》','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','');
/*!40000 ALTER TABLE `biz_isay` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_nav_category`
--

DROP TABLE IF EXISTS `biz_nav_category`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_nav_category` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT '分类ID',
  `name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '分类名称和图标',
  `sort` int NOT NULL DEFAULT '0' COMMENT '排序',
  PRIMARY KEY (`id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=11 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_nav_category`
--

LOCK TABLES `biz_nav_category` WRITE;
/*!40000 ALTER TABLE `biz_nav_category` DISABLE KEYS */;
INSERT INTO `biz_nav_category` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',1,'常用工具',1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',2,'技术文档',2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',3,'AI 平台',3),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',4,'设计资源',4),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',5,'社区论坛',5);
/*!40000 ALTER TABLE `biz_nav_category` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_nav_website`
--

DROP TABLE IF EXISTS `biz_nav_website`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_nav_website` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT '网站ID',
  `name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '网站名称',
  `description` varchar(200) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '网站描述',
  `url` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '网站链接',
  `color` varchar(7) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '图标背景色',
  `sort` int NOT NULL DEFAULT '0' COMMENT '排序',
  `categoryId` int NOT NULL COMMENT '分类ID',
  PRIMARY KEY (`id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=35 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_nav_website`
--

LOCK TABLES `biz_nav_website` WRITE;
/*!40000 ALTER TABLE `biz_nav_website` DISABLE KEYS */;
INSERT INTO `biz_nav_website` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',1,'GitHub','全球最大的代码托管平台','https://github.com','#24292e',1,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',2,'Google','搜索引擎','https://www.google.com','#4285F4',2,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',3,'DeepL','AI 翻译工具','https://www.deepl.com','#0F2B46',3,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',4,'Excalidraw','在线白板绘图工具','https://excalidraw.com','#6965DB',4,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',5,'MDN Web Docs','Mozilla 开发者文档','https://developer.mozilla.org','#1B1B1B',1,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',6,'Vue.js','渐进式 JavaScript 框架','https://vuejs.org','#42B883',2,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',7,'NestJS','Node.js 企业级框架','https://nestjs.com','#E0234E',3,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',8,'TypeScript','JavaScript 超集','https://www.typescriptlang.org','#3178C6',4,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',9,'Rust Book','Rust 官方教程','https://doc.rust-lang.org/book/','#DEA584',5,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',10,'Go 文档','Go 官方文档','https://go.dev/doc/','#00ADD8',6,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',11,'Claude','Anthropic 对话式 AI','https://claude.ai','#D4A27F',1,3),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',12,'ChatGPT','OpenAI 对话式 AI','https://chat.openai.com','#10A37F',2,3),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',13,'Midjourney','AI 图像生成','https://www.midjourney.com','#1A1A2E',3,3),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',14,'Figma','在线设计协作工具','https://www.figma.com','#F24E1E',1,4),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',15,'Dribbble','设计师作品展示社区','https://dribbble.com','#EA4C89',2,4),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',16,'iconfont','阿里图标库','https://www.iconfont.cn','#FE6256',3,4),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',17,'Stack Overflow','程序员问答社区','https://stackoverflow.com','#F48024',1,5),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',18,'V2EX','创意工作者社区','https://www.v2ex.com','#1A1A1A',2,5),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',19,'Hacker News','技术创业资讯','https://news.ycombinator.com','#FF6600',3,5);
/*!40000 ALTER TABLE `biz_nav_website` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_proxy`
--

DROP TABLE IF EXISTS `biz_proxy`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_proxy` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT '代理ID',
  `name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '代理名称',
  `url` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '代理地址 (http://host:port 或 socks5://user:pass@host:port)',
  `status` tinyint NOT NULL DEFAULT '1' COMMENT '状态 (1=启用 2=禁用 3=故障)',
  `is_healthy` tinyint NOT NULL DEFAULT '1' COMMENT '健康状态 (1=健康 0=不健康)',
  `last_health_check` datetime DEFAULT NULL COMMENT '最后健康检查时间',
  `health_check_failures` int NOT NULL DEFAULT '0' COMMENT '连续健康检查失败次数',
  `total_requests` bigint NOT NULL DEFAULT '0' COMMENT '总请求数',
  `success_requests` bigint NOT NULL DEFAULT '0' COMMENT '成功请求数',
  `avg_latency_ms` int NOT NULL DEFAULT '0' COMMENT '平均延迟(ms)',
  `base_weight` int NOT NULL DEFAULT '30' COMMENT '基础权重 (0-100), Tier1=100 Tier2=60 Tier3=30',
  `tier` tinyint NOT NULL DEFAULT '3' COMMENT '代理等级 (1=金牌 2=银牌 3=铜牌)',
  `soft_concurrency_limit` int NOT NULL DEFAULT '0' COMMENT '软并发上限（延迟拐点）',
  `hard_concurrency_limit` int NOT NULL DEFAULT '0' COMMENT '硬并发上限（失败拐点）',
  `last_capacity_probe` datetime DEFAULT NULL COMMENT '上次容量探测时间',
  `transport_config` json DEFAULT NULL COMMENT '传输层配置 (per-proxy override)',
  `expires_at` datetime DEFAULT NULL COMMENT '代理到期时间(空=永不过期)',
  `fallback_mode` varchar(20) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT 'none' COMMENT '到期回退模式: none(不动)/direct(直连)/proxy(切备用)',
  `backup_proxy_id` int DEFAULT NULL COMMENT '备用代理 ID(fallback_mode=proxy 时用)',
  `expiry_warn_days` int NOT NULL DEFAULT '0' COMMENT '到期前预警天数(0=不预警)',
  PRIMARY KEY (`id`) USING BTREE,
  KEY `idx_proxy_status` (`status`,`is_healthy`) USING BTREE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_proxy`
--

LOCK TABLES `biz_proxy` WRITE;
/*!40000 ALTER TABLE `biz_proxy` DISABLE KEYS */;
INSERT INTO `biz_proxy` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','金牌节点，低延迟',1,'US-Premium-01','http://10.0.1.10:8080',1,1,'2026-06-25 08:00:00',0,12580,12102,45,100,1,50,100,'2026-06-25 08:00:00',NULL,'2027-06-26 00:00:00','none',NULL,30),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','银牌节点',2,'JP-Standard-01','http://10.0.2.20:8080',1,1,'2026-06-25 08:00:00',0,8340,7920,82,60,2,30,60,'2026-06-25 08:00:00',NULL,'2027-03-01 00:00:00','direct',NULL,7),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','铜牌节点',3,'HK-Basic-01','socks5://10.0.3.30:1080',1,1,'2026-06-25 08:00:00',0,3560,3210,120,30,3,15,30,'2026-06-25 08:00:00',NULL,NULL,'none',NULL,0),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','已禁用的备用节点',4,'SG-Backup-01','http://10.0.4.40:8080',2,0,NULL,3,0,0,0,30,3,0,0,NULL,NULL,NULL,'none',NULL,0),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','故障节点演示',5,'DE-Fault-01','http://10.0.5.50:8080',3,0,'2026-06-25 00:00:00',5,920,410,350,30,3,10,20,'2026-06-25 00:00:00',NULL,'2026-12-31 00:00:00','proxy',1,14);
/*!40000 ALTER TABLE `biz_proxy` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_proxy_config`
--

DROP TABLE IF EXISTS `biz_proxy_config`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_proxy_config` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'ID',
  `config_key` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '配置键',
  `config_value` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '配置值',
  `description` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '描述',
  `config_json` json DEFAULT NULL COMMENT 'JSON 配置',
  PRIMARY KEY (`id`) USING BTREE,
  UNIQUE KEY `uk_config_key` (`config_key`)
) ENGINE=InnoDB AUTO_INCREMENT=3 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_proxy_config`
--

LOCK TABLES `biz_proxy_config` WRITE;
/*!40000 ALTER TABLE `biz_proxy_config` DISABLE KEYS */;
INSERT INTO `biz_proxy_config` VALUES ('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',1,'health_check','','健康检查配置','{\"cronEnabled\": false}'),('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',2,'transport','','传输层配置','{\"allowH2\": false, \"tcpNoDelay\": true, \"tcpKeepAlive\": true, \"socksTlsVerify\": false, \"tlsFingerprintProfileId\": 0}');
/*!40000 ALTER TABLE `biz_proxy_config` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_proxy_group`
--

DROP TABLE IF EXISTS `biz_proxy_group`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_proxy_group` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT '分组ID',
  `name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '分组名称',
  `description` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '描述',
  `status` tinyint NOT NULL DEFAULT '1' COMMENT '状态 (1=启用 0=禁用)',
  `sort` int NOT NULL DEFAULT '0' COMMENT '排序',
  `transport_config` json DEFAULT NULL COMMENT '传输层配置 (per-group override)',
  PRIMARY KEY (`id`) USING BTREE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_proxy_group`
--

LOCK TABLES `biz_proxy_group` WRITE;
/*!40000 ALTER TABLE `biz_proxy_group` DISABLE KEYS */;
INSERT INTO `biz_proxy_group` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','生产环境主力分组',1,'生产环境','生产环境使用的代理节点',1,1,NULL),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','测试用分组',2,'测试环境','测试和调试用的代理节点',1,2,NULL),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',3,'备用池','故障切换备用节点',0,3,NULL);
/*!40000 ALTER TABLE `biz_proxy_group` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_proxy_group_rel`
--

DROP TABLE IF EXISTS `biz_proxy_group_rel`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_proxy_group_rel` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT,
  `proxy_id` int NOT NULL COMMENT '代理ID',
  `group_id` int NOT NULL COMMENT '分组ID',
  PRIMARY KEY (`id`) USING BTREE,
  KEY `idx_proxy_group_rel_proxy` (`proxy_id`) USING BTREE,
  KEY `idx_proxy_group_rel_group` (`group_id`) USING BTREE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_proxy_group_rel`
--

LOCK TABLES `biz_proxy_group_rel` WRITE;
/*!40000 ALTER TABLE `biz_proxy_group_rel` DISABLE KEYS */;
INSERT INTO `biz_proxy_group_rel` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',1,1,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',2,2,1),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',3,3,2),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',4,4,3),('2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','',5,5,3);
/*!40000 ALTER TABLE `biz_proxy_group_rel` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `biz_tls_fingerprint_profile`
--

DROP TABLE IF EXISTS `biz_tls_fingerprint_profile`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `biz_tls_fingerprint_profile` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL DEFAULT '' COMMENT '备注',
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'ID',
  `name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci NOT NULL COMMENT '配置名称',
  `description` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '描述',
  `ciphers` text CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci COMMENT 'OpenSSL cipher 字符串',
  `ecdh_curve` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '椭圆曲线 (如 X25519:P-256:P-384)',
  `sigalgs` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT '签名算法',
  `alpn_protocols` json DEFAULT NULL COMMENT 'ALPN 协议列表',
  `min_version` varchar(20) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT 'TLS 最低版本 (TLSv1.2 | TLSv1.3)',
  `max_version` varchar(20) CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci DEFAULT NULL COMMENT 'TLS 最高版本 (TLSv1.2 | TLSv1.3)',
  `enable_grease` tinyint NOT NULL DEFAULT '0' COMMENT 'Go utls: 启用 GREASE',
  `cipher_suites_raw` json DEFAULT NULL COMMENT 'Go utls: cipher suite uint16 数组',
  `curves_raw` json DEFAULT NULL COMMENT 'Go utls: 椭圆曲线 uint16 数组',
  `point_formats` json DEFAULT NULL COMMENT 'Go utls: point format uint16 数组',
  `signature_algs_raw` json DEFAULT NULL COMMENT 'Go utls: 签名算法 uint16 数组',
  `supported_versions` json DEFAULT NULL COMMENT 'Go utls: 支持的 TLS 版本 uint16 数组',
  `key_share_groups` json DEFAULT NULL COMMENT 'Go utls: key share 分组 uint16 数组',
  `psk_modes` json DEFAULT NULL COMMENT 'Go utls: PSK 模式 uint16 数组',
  `extensions` json DEFAULT NULL COMMENT 'Go utls: 扩展 ID uint16 数组(按发送顺序)',
  `is_builtin` tinyint NOT NULL DEFAULT '0' COMMENT '内置配置(不可删)',
  `status` tinyint NOT NULL DEFAULT '1' COMMENT '状态 (1=启用 0=禁用)',
  `sort` int NOT NULL DEFAULT '0' COMMENT '排序',
  PRIMARY KEY (`id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=15 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `biz_tls_fingerprint_profile`
--

LOCK TABLES `biz_tls_fingerprint_profile` WRITE;
/*!40000 ALTER TABLE `biz_tls_fingerprint_profile` DISABLE KEYS */;
INSERT INTO `biz_tls_fingerprint_profile` VALUES ('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',10,'Chrome 136+','Chrome 136+ on Windows/macOS TLS fingerprint (2026)','TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA','X25519:P-256:P-384','ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:rsa_pkcs1_sha256:ecdsa_secp384r1_sha384:rsa_pss_rsae_sha384:rsa_pkcs1_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha512','[\"h2\", \"http/1.1\"]','TLSv1.2','TLSv1.3',0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,0),('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',11,'Firefox 144+','Firefox 144+ TLS fingerprint (2026)','TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_256_GCM_SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES128-SHA:ECDHE-RSA-AES256-SHA:AES128-GCM-SHA256:AES256-GCM-SHA384:AES128-SHA:AES256-SHA','X25519:P-256:P-384:P-521','ecdsa_secp256r1_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512','[\"h2\", \"http/1.1\"]','TLSv1.2','TLSv1.3',0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,1),('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',12,'Safari 18.4 (macOS)','Safari 18.4 on macOS Sequoia TLS fingerprint (2026)','TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA','X25519:P-256:P-384:P-521','ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512','[\"h2\", \"http/1.1\"]','TLSv1.2','TLSv1.3',0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,2),('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',13,'Safari 26 (macOS Tahoe)','Safari 26 on macOS Tahoe TLS fingerprint (2026)','TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES256-SHA:ECDHE-ECDSA-AES128-SHA:ECDHE-RSA-AES256-SHA:ECDHE-RSA-AES128-SHA:AES256-GCM-SHA384:AES128-GCM-SHA256:AES256-SHA:AES128-SHA','X25519:P-256:P-384:P-521','ecdsa_secp256r1_sha256:rsa_pss_rsae_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256:rsa_pkcs1_sha384:rsa_pkcs1_sha512','[\"h2\", \"http/1.1\"]','TLSv1.2','TLSv1.3',0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,3),('2026-06-20 09:26:57','2026-06-20 09:26:57','','','',14,'Node.js 24.x','Node.js 24.x default TLS (OpenSSL defaults)',NULL,'X25519:P-256:P-384',NULL,'[\"http/1.1\"]','TLSv1.2','TLSv1.3',0,NULL,NULL,NULL,NULL,NULL,NULL,NULL,NULL,1,1,4);
/*!40000 ALTER TABLE `biz_tls_fingerprint_profile` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `file`
--

DROP TABLE IF EXISTS `file`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `file` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '文件编号',
  `config_id` int NOT NULL DEFAULT '0' COMMENT '存储配置编号',
  `name` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '原始文件名',
  `path` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '存储路径',
  `url` varchar(1024) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '访问地址',
  `type` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '文件类型',
  `size` int NOT NULL DEFAULT '0' COMMENT '文件大小',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `file`
--

LOCK TABLES `file` WRITE;
/*!40000 ALTER TABLE `file` DISABLE KEYS */;
/*!40000 ALTER TABLE `file` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `file_config`
--

DROP TABLE IF EXISTS `file_config`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `file_config` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '配置编号',
  `name` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '配置名',
  `storage` varchar(16) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'local' COMMENT '存储类型（local/s3/ftp/sftp）',
  `config` json NOT NULL COMMENT '存储参数 JSON',
  `master` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '是否主配置（0否 1是）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `file_config`
--

LOCK TABLES `file_config` WRITE;
/*!40000 ALTER TABLE `file_config` DISABLE KEYS */;
INSERT INTO `file_config` VALUES (1,'本地存储','local','{\"basePath\": \"../server_data/shared/uploads\", \"domain\": \"/upload\"}','1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','默认本地文件存储'),(2,'S3 对象存储(演示)','s3','{\"endpoint\": \"https://s3.amazonaws.com\", \"bucket\": \"qadmin-demo\", \"accessKey\": \"DEMO_ACCESS_KEY\", \"secretKey\": \"DEMO_SECRET_KEY\", \"region\": \"ap-east-1\"}','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','AWS S3 演示配置，需替换为真实凭证');
/*!40000 ALTER TABLE `file_config` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `gen_table`
--

DROP TABLE IF EXISTS `gen_table`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `gen_table` (
  `table_id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `table_name` varchar(200) NOT NULL DEFAULT '' COMMENT '表名称',
  `table_comment` varchar(500) NOT NULL DEFAULT '' COMMENT '表描述',
  `class_name` varchar(100) NOT NULL DEFAULT '' COMMENT '实体类名称',
  `tpl_category` varchar(200) NOT NULL DEFAULT 'crud' COMMENT '模板类型（crud 单表 / tree 树表）',
  `package_name` varchar(200) NOT NULL DEFAULT '' COMMENT '生成包路径',
  `module_name` varchar(30) NOT NULL DEFAULT '' COMMENT '模块名（如 system / biz）',
  `business_name` varchar(30) NOT NULL DEFAULT '' COMMENT '业务名（如 user）',
  `function_name` varchar(50) NOT NULL DEFAULT '' COMMENT '功能名（如 用户）',
  `function_author` varchar(50) NOT NULL DEFAULT '' COMMENT '作者',
  `gen_type` char(1) NOT NULL DEFAULT '0' COMMENT '生成方式（0 zip 下载 / 1 写入自定义路径）',
  `gen_path` varchar(200) NOT NULL DEFAULT '/' COMMENT '生成路径（gen_type=1 时使用）',
  `parent_menu_id` int DEFAULT NULL COMMENT '上级菜单ID',
  `tree_code` varchar(100) NOT NULL DEFAULT '' COMMENT '树编码字段',
  `tree_parent_code` varchar(100) NOT NULL DEFAULT '' COMMENT '树父编码字段',
  `tree_name` varchar(100) NOT NULL DEFAULT '' COMMENT '树名称字段',
  `sub_table_name` varchar(64) NOT NULL DEFAULT '' COMMENT '子表名',
  `sub_table_fk_name` varchar(64) NOT NULL DEFAULT '' COMMENT '子表外键名',
  `create_by` varchar(30) NOT NULL DEFAULT '' COMMENT '创建人',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_by` varchar(30) NOT NULL DEFAULT '' COMMENT '更新人',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`table_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='代码生成业务表';
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `gen_table`
--

LOCK TABLES `gen_table` WRITE;
/*!40000 ALTER TABLE `gen_table` DISABLE KEYS */;
/*!40000 ALTER TABLE `gen_table` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `gen_table_column`
--

DROP TABLE IF EXISTS `gen_table_column`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `gen_table_column` (
  `column_id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `table_id` int NOT NULL DEFAULT '0' COMMENT '归属表编号',
  `column_name` varchar(200) NOT NULL DEFAULT '' COMMENT '列名',
  `column_comment` varchar(500) NOT NULL DEFAULT '' COMMENT '列描述',
  `column_type` varchar(100) NOT NULL DEFAULT '' COMMENT '列物理类型',
  `java_type` varchar(100) NOT NULL DEFAULT 'String' COMMENT '类型（Long/String/Date 等）',
  `java_field` varchar(200) NOT NULL DEFAULT '' COMMENT '属性名（camelCase）',
  `is_pk` char(1) NOT NULL DEFAULT '0' COMMENT '是否主键（1是）',
  `is_increment` char(1) NOT NULL DEFAULT '0' COMMENT '是否自增（1是）',
  `is_required` char(1) NOT NULL DEFAULT '0' COMMENT '是否必填（1是）',
  `is_insert` char(1) NOT NULL DEFAULT '0' COMMENT '是否新增字段（1是）',
  `is_edit` char(1) NOT NULL DEFAULT '0' COMMENT '是否编辑字段（1是）',
  `is_list` char(1) NOT NULL DEFAULT '0' COMMENT '是否列表字段（1是）',
  `is_query` char(1) NOT NULL DEFAULT '0' COMMENT '是否查询字段（1是）',
  `query_type` varchar(200) NOT NULL DEFAULT 'EQ' COMMENT '查询方式（EQ/NE/GT/GTE/LT/LTE/LIKE/BETWEEN）',
  `html_type` varchar(200) NOT NULL DEFAULT 'input' COMMENT '显示类型（input/textarea/select/radio/checkbox/datetime/imageUpload/fileUpload）',
  `dict_type` varchar(200) NOT NULL DEFAULT '' COMMENT '字典类型',
  `sort` int NOT NULL DEFAULT '0' COMMENT '排序',
  `create_by` varchar(30) NOT NULL DEFAULT '' COMMENT '创建人',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_by` varchar(30) NOT NULL DEFAULT '' COMMENT '更新人',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`column_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_0900_ai_ci COMMENT='代码生成字段表';
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `gen_table_column`
--

LOCK TABLES `gen_table_column` WRITE;
/*!40000 ALTER TABLE `gen_table_column` DISABLE KEYS */;
/*!40000 ALTER TABLE `gen_table_column` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mail_account`
--

DROP TABLE IF EXISTS `mail_account`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mail_account` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '账号编号',
  `name` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '别名',
  `mail` varchar(128) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '发件邮箱',
  `username` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'SMTP 用户名',
  `password` varchar(256) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'SMTP 密码',
  `host` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'SMTP 主机',
  `port` int NOT NULL DEFAULT '465' COMMENT 'SMTP 端口',
  `ssl` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '1' COMMENT '是否SSL（0否 1是）',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mail_account`
--

LOCK TABLES `mail_account` WRITE;
/*!40000 ALTER TABLE `mail_account` DISABLE KEYS */;
INSERT INTO `mail_account` VALUES (1,'系统通知邮箱','noreply@example.com','noreply@example.com','demo_password_replace','smtp.example.com',465,'1','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','系统自动发送通知使用，需替换为真实 SMTP 凭证'),(2,'运营邮箱','ops@example.com','ops@example.com','demo_password_replace','smtp.example.com',465,'1','1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','运营活动邮件发送');
/*!40000 ALTER TABLE `mail_account` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mail_log`
--

DROP TABLE IF EXISTS `mail_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mail_log` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '日志编号',
  `account_id` int NOT NULL DEFAULT '0' COMMENT '账号编号',
  `template_id` int NOT NULL DEFAULT '0' COMMENT '模板编号',
  `template_code` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '模板编码',
  `to_mail` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '收件邮箱',
  `title` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '主题',
  `content` text COLLATE utf8mb4_unicode_ci COMMENT '正文',
  `send_status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '发送状态（0待发 1成功 2失败）',
  `error_msg` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '失败原因',
  `create_time` datetime NOT NULL COMMENT '创建时间',
  PRIMARY KEY (`id`),
  KEY `idx_to_mail` (`to_mail`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mail_log`
--

LOCK TABLES `mail_log` WRITE;
/*!40000 ALTER TABLE `mail_log` DISABLE KEYS */;
INSERT INTO `mail_log` VALUES (1,1,1,'mail_verify_code','zhangsan@example.com','验证码通知','尊敬的用户，您的验证码为 831025，有效期 5 分钟，请勿泄露。','1','','2026-06-25 08:00:00'),(2,1,2,'mail_reset_password','lisi@example.com','密码已重置','您的账号 lisi 密码已由管理员重置，新密码为 123456，请尽快登录修改。','1','','2026-06-25 08:00:00'),(3,1,1,'mail_verify_code','wangwu@example.com','验证码通知','尊敬的用户，您的验证码为 294716，有效期 5 分钟，请勿泄露。','2','Connection refused: smtp.example.com:465','2026-06-25 00:00:00');
/*!40000 ALTER TABLE `mail_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mail_template`
--

DROP TABLE IF EXISTS `mail_template`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mail_template` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '模板编号',
  `code` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板编码',
  `name` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '模板名',
  `nickname` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '发件人昵称',
  `title` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '邮件主题',
  `content` text COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '邮件正文',
  `account_id` int NOT NULL DEFAULT '0' COMMENT '账号编号',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_code` (`code`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mail_template`
--

LOCK TABLES `mail_template` WRITE;
/*!40000 ALTER TABLE `mail_template` DISABLE KEYS */;
INSERT INTO `mail_template` VALUES (1,'mail_verify_code','邮箱验证码','qadmin','验证码通知','尊敬的用户，您的验证码为 {code}，有效期 {minutes} 分钟，请勿泄露。',1,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','注册/找回密码验证码'),(2,'mail_reset_password','密码重置通知','qadmin','密码已重置','您的账号 {userName} 密码已由管理员重置，新密码为 {password}，请尽快登录修改。',1,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','管理员重置密码后发送'),(3,'mail_account_lock','账号锁定通知','qadmin','账号安全提醒','您的账号 {userName} 因连续 {count} 次密码错误已被临时锁定 {minutes} 分钟。如非本人操作，请立即联系管理员。',1,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','连续登录失败锁定提醒');
/*!40000 ALTER TABLE `mail_template` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mon_job_log`
--

DROP TABLE IF EXISTS `mon_job_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mon_job_log` (
  `job_log_id` int NOT NULL AUTO_INCREMENT COMMENT '任务日志ID',
  `job_name` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '任务名称',
  `job_group` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '任务组名',
  `invoke_target` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '调用目标字符串',
  `job_message` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '日志信息',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '执行状态（0正常 1失败）',
  `exception_info` varchar(2000) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '异常信息',
  `create_time` datetime(6) NOT NULL DEFAULT CURRENT_TIMESTAMP(6) COMMENT '创建时间',
  PRIMARY KEY (`job_log_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=1952 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mon_job_log`
--

LOCK TABLES `mon_job_log` WRITE;
/*!40000 ALTER TABLE `mon_job_log` DISABLE KEYS */;
/*!40000 ALTER TABLE `mon_job_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mon_logininfor`
--

DROP TABLE IF EXISTS `mon_logininfor`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mon_logininfor` (
  `info_id` int NOT NULL AUTO_INCREMENT COMMENT '访问ID',
  `user_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '用户账号',
  `ipaddr` varchar(128) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '登录IP地址',
  `login_location` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '登录地点',
  `browser` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '浏览器类型',
  `os` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '浏览器操作系统类型',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '登录状态（0成功 1失败）',
  `msg` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '提示消息',
  `login_time` datetime NOT NULL COMMENT '访问时间',
  `risk_score` tinyint unsigned NOT NULL DEFAULT '0' COMMENT '风险评分',
  `risk_detail` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '风险详情',
  PRIMARY KEY (`info_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=21 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mon_logininfor`
--

LOCK TABLES `mon_logininfor` WRITE;
/*!40000 ALTER TABLE `mon_logininfor` DISABLE KEYS */;
INSERT INTO `mon_logininfor` VALUES (1,'admin','127.0.0.1','内网','Chrome 136','Windows 10','0','登录成功','2026-06-26 00:00:00',0,''),(2,'zhangsan','192.168.1.100','内网','Firefox 144','macOS','0','登录成功','2026-06-26 01:15:00',0,''),(3,'lisi','192.168.1.101','内网','Safari 18','macOS','0','登录成功','2026-06-26 02:30:00',0,''),(4,'wangwu','203.0.113.42','北京市','Chrome 136','Windows 11','0','登录成功','2026-06-25 06:22:00',15,'新设备首次登录'),(5,'zhaoliu','10.0.0.50','内网','Edge 136','Windows 10','1','账号已停用','2026-06-25 08:00:00',0,''),(6,'unknown','198.51.100.7','海外','curl/8.5','Linux','1','用户不存在','2026-06-23 19:45:00',85,'非浏览器客户端,境外IP');
/*!40000 ALTER TABLE `mon_logininfor` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `mon_oper_log`
--

DROP TABLE IF EXISTS `mon_oper_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `mon_oper_log` (
  `oper_id` int NOT NULL AUTO_INCREMENT COMMENT '日志主键',
  `title` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '模块标题',
  `business_type` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '业务类型',
  `method` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '方法名称',
  `request_method` varchar(10) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '请求方式',
  `operator_type` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '操作类别（0其它 1后台用户 2手机端用户）',
  `oper_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '操作人员',
  `dept_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '部门名称',
  `oper_url` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '请求URL',
  `oper_ip` varchar(128) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '主机地址',
  `oper_location` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '操作地点',
  `oper_param` varchar(2000) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '请求参数',
  `json_result` varchar(2000) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '返回参数',
  `status` int NOT NULL DEFAULT '0' COMMENT '操作状态（0正常 1异常）',
  `errorMsg` varchar(2000) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '返回参数',
  `oper_time` datetime NOT NULL COMMENT '操作时间',
  PRIMARY KEY (`oper_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=8 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `mon_oper_log`
--

LOCK TABLES `mon_oper_log` WRITE;
/*!40000 ALTER TABLE `mon_oper_log` DISABLE KEYS */;
INSERT INTO `mon_oper_log` VALUES (1,'用户管理','2','UserController.create','POST','1','admin','研发部','/api/system/user','127.0.0.1','内网','{\"userName\":\"zhangsan\",\"nickName\":\"张三\"}','',0,'','2026-06-26 00:30:00'),(2,'角色管理','3','RoleController.update','PUT','1','admin','研发部','/api/system/role/2','127.0.0.1','内网','{\"roleId\":2,\"roleName\":\"普通角色\"}','',0,'','2026-06-26 01:00:00'),(3,'菜单管理','2','MenuController.create','POST','1','admin','研发部','/api/system/menu','127.0.0.1','内网','{\"menuName\":\"导航管理\",\"menuType\":\"C\"}','',0,'','2026-06-26 01:15:00'),(4,'字典管理','6','DictDataController.export','GET','1','admin','研发部','/api/system/dict/data/export','127.0.0.1','内网','{}','',0,'','2026-06-26 02:00:00'),(5,'用户管理','4','UserController.remove','DELETE','1','admin','研发部','/api/system/user/99','127.0.0.1','内网','{\"userId\":99}','',1,'用户不存在','2026-06-25 08:45:00');
/*!40000 ALTER TABLE `mon_oper_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `notify_message`
--

DROP TABLE IF EXISTS `notify_message`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `notify_message` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '消息编号',
  `user_id` int NOT NULL DEFAULT '0' COMMENT '接收用户编号',
  `template_id` int NOT NULL DEFAULT '0' COMMENT '模板编号',
  `template_code` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '模板编码',
  `template_nickname` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '发送人昵称',
  `template_content` text COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '渲染后内容',
  `template_type` varchar(32) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'system' COMMENT '分类',
  `read_status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '是否已读（0未读 1已读）',
  `read_time` datetime DEFAULT NULL COMMENT '阅读时间',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_user_id` (`user_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `notify_message`
--

LOCK TABLES `notify_message` WRITE;
/*!40000 ALTER TABLE `notify_message` DISABLE KEYS */;
INSERT INTO `notify_message` VALUES (1,1,1,'notify_system_update','系统管理员','系统已升级至最新版本 v2.0，新增导航管理、代理池、多语言等功能，请查看更新日志。','system','1','2026-06-25 08:00:00','2026-06-25 00:00:00','2026-06-25 08:00:00','admin','admin',''),(2,1,2,'notify_security_alert','安全中心','检测到您的账号于 2026-06-25 08:30 从新 IP 地址 (203.0.113.42) 登录，如非本人操作请立即修改密码。','system','0',NULL,'2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(3,2,3,'notify_task_assign','项目管理','您有一个新的待办任务：完成用户管理模块的单元测试，截止日期 2026-07-01。','notice','0',NULL,'2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(4,1,1,'notify_system_update','系统管理员','定时任务模块已上线，支持 cron 表达式配置，详见系统监控-定时任务。','system','0',NULL,'2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin',''),(5,2,4,'notify_promotion','运营通知','恭喜您获得 VIP 体验资格，有效期至 2026-07-31，快去体验高级功能吧。','notice','1','2026-06-25 08:00:00','2026-06-23 16:00:00','2026-06-25 08:00:00','admin','admin','');
/*!40000 ALTER TABLE `notify_message` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `notify_template`
--

DROP TABLE IF EXISTS `notify_template`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `notify_template` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '模板编号',
  `name` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板名',
  `code` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板编码',
  `nickname` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '发送人昵称',
  `content` text COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板内容',
  `type` varchar(32) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'system' COMMENT '分类',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_code` (`code`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `notify_template`
--

LOCK TABLES `notify_template` WRITE;
/*!40000 ALTER TABLE `notify_template` DISABLE KEYS */;
INSERT INTO `notify_template` VALUES (1,'系统升级通知','notify_system_update','系统管理员','系统已升级至 {version} 版本，{content}','system','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','系统版本升级时推送'),(2,'安全告警','notify_security_alert','安全中心','检测到您的账号于 {loginTime} 从新 IP 地址 ({ipAddress}) 登录，如非本人操作请立即修改密码。','system','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','异地登录告警'),(3,'任务分配','notify_task_assign','项目管理','您有一个新的待办任务：{taskName}，截止日期 {deadline}。','notice','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','给用户分配任务时发送'),(4,'运营推广','notify_promotion','运营通知','{content}','notice','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','运营活动推送');
/*!40000 ALTER TABLE `notify_template` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sensitive_word`
--

DROP TABLE IF EXISTS `sensitive_word`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sensitive_word` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `word` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '敏感词',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_word` (`word`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sensitive_word`
--

LOCK TABLES `sensitive_word` WRITE;
/*!40000 ALTER TABLE `sensitive_word` DISABLE KEYS */;
INSERT INTO `sensitive_word` VALUES (1,'测试敏感词A','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','演示用'),(2,'测试敏感词B','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','演示用'),(3,'测试敏感词C','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','演示用'),(4,'违禁示例','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','演示用'),(5,'广告推销','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','演示用'),(6,'已停用词','1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','停用状态演示');
/*!40000 ALTER TABLE `sensitive_word` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sms_channel`
--

DROP TABLE IF EXISTS `sms_channel`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sms_channel` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '渠道编号',
  `signature` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '短信签名',
  `code` varchar(32) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '渠道编码',
  `api_url` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '网关地址',
  `api_key` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'accessKey',
  `api_secret` varchar(256) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'accessSecret',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sms_channel`
--

LOCK TABLES `sms_channel` WRITE;
/*!40000 ALTER TABLE `sms_channel` DISABLE KEYS */;
INSERT INTO `sms_channel` VALUES (1,'qadmin','aliyun','https://dysmsapi.aliyuncs.com','DEMO_ACCESS_KEY_ID','DEMO_ACCESS_KEY_SECRET','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','阿里云短信(演示)，需替换为真实 AccessKey'),(2,'qadmin','tencent','https://sms.tencentcloudapi.com','DEMO_SECRET_ID','DEMO_SECRET_KEY','1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','腾讯云短信(演示)，需替换为真实凭证');
/*!40000 ALTER TABLE `sms_channel` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sms_log`
--

DROP TABLE IF EXISTS `sms_log`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sms_log` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '日志编号',
  `channel_id` int NOT NULL DEFAULT '0' COMMENT '渠道编号',
  `template_id` int NOT NULL DEFAULT '0' COMMENT '模板编号',
  `template_code` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '模板编码',
  `mobile` varchar(20) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '手机号',
  `content` text COLLATE utf8mb4_unicode_ci COMMENT '渲染后内容',
  `params` text COLLATE utf8mb4_unicode_ci COMMENT '参数 JSON',
  `send_status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '发送状态（0待发 1成功 2失败）',
  `error_msg` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '失败原因',
  `create_time` datetime NOT NULL COMMENT '创建时间',
  PRIMARY KEY (`id`),
  KEY `idx_mobile` (`mobile`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sms_log`
--

LOCK TABLES `sms_log` WRITE;
/*!40000 ALTER TABLE `sms_log` DISABLE KEYS */;
INSERT INTO `sms_log` VALUES (1,1,1,'sms_verify_code','13800138001','您的验证码为 831025，5 分钟内有效，请勿泄露。','{\"code\": \"831025\", \"minutes\": \"5\"}','1','','2026-06-25 08:00:00'),(2,1,2,'sms_reset_password','13800138002','您正在重置密码，验证码 294716，5 分钟内有效。','{\"code\": \"294716\"}','1','','2026-06-25 08:00:00'),(3,1,1,'sms_verify_code','13800138003','您的验证码为 550183，5 分钟内有效，请勿泄露。','{\"code\": \"550183\", \"minutes\": \"5\"}','2','发送频率超限','2026-06-25 00:00:00');
/*!40000 ALTER TABLE `sms_log` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sms_template`
--

DROP TABLE IF EXISTS `sms_template`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sms_template` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '模板编号',
  `code` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板编码',
  `name` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '模板名',
  `content` text COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '模板内容',
  `api_template_id` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '渠道侧模板ID',
  `channel_id` int NOT NULL DEFAULT '0' COMMENT '渠道编号',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_code` (`code`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sms_template`
--

LOCK TABLES `sms_template` WRITE;
/*!40000 ALTER TABLE `sms_template` DISABLE KEYS */;
INSERT INTO `sms_template` VALUES (1,'sms_verify_code','登录验证码','您的验证码为 {code}，{minutes} 分钟内有效，请勿泄露。','SMS_123456789',1,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','登录/注册验证码'),(2,'sms_reset_password','密码重置验证码','您正在重置密码，验证码 {code}，5 分钟内有效。','SMS_987654321',1,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','找回密码验证码'),(3,'sms_order_notify','订单通知','您的订单 {orderNo} 已{status}，如有疑问请联系客服。','SMS_111222333',1,'1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','订单状态变更通知(停用演示)');
/*!40000 ALTER TABLE `sms_template` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `social_client`
--

DROP TABLE IF EXISTS `social_client`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `social_client` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `name` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '名称',
  `type` varchar(32) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '平台类型',
  `client_id` varchar(256) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'clientId',
  `client_secret` varchar(256) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT 'clientSecret',
  `authorize_url` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '授权地址',
  `token_url` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '令牌地址',
  `user_info_url` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '用户信息地址',
  `scope` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '授权范围',
  `openid_field` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'id' COMMENT 'openid 字段名',
  `nickname_field` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'name' COMMENT '昵称字段名',
  `avatar_field` varchar(64) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT 'avatar_url' COMMENT '头像字段名',
  `status` char(1) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_type` (`type`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `social_client`
--

LOCK TABLES `social_client` WRITE;
/*!40000 ALTER TABLE `social_client` DISABLE KEYS */;
INSERT INTO `social_client` VALUES (1,'GitHub 登录','github','DEMO_CLIENT_ID','DEMO_CLIENT_SECRET','https://github.com/login/oauth/authorize','https://github.com/login/oauth/access_token','https://api.github.com/user','read:user','id','login','avatar_url','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','GitHub OAuth 演示，需替换 clientId/clientSecret'),(2,'Google 登录','google','DEMO_CLIENT_ID','DEMO_CLIENT_SECRET','https://accounts.google.com/o/oauth2/v2/auth','https://oauth2.googleapis.com/token','https://www.googleapis.com/oauth2/v3/userinfo','openid profile email','sub','name','picture','1','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','Google OAuth 演示(停用)');
/*!40000 ALTER TABLE `social_client` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `social_user`
--

DROP TABLE IF EXISTS `social_user`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `social_user` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `client_type` varchar(32) COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '平台类型',
  `openid` varchar(256) COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '第三方标识',
  `nickname` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '昵称',
  `avatar` varchar(512) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '头像',
  `raw_info` text COLLATE utf8mb4_unicode_ci COMMENT '原始信息',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_type_openid` (`client_type`,`openid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `social_user`
--

LOCK TABLES `social_user` WRITE;
/*!40000 ALTER TABLE `social_user` DISABLE KEYS */;
/*!40000 ALTER TABLE `social_user` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `social_user_bind`
--

DROP TABLE IF EXISTS `social_user_bind`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `social_user_bind` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '编号',
  `user_id` int NOT NULL DEFAULT '0' COMMENT '后台用户编号',
  `client_type` varchar(32) COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '平台类型',
  `social_user_id` int NOT NULL DEFAULT '0' COMMENT '社交用户编号',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  KEY `idx_user_id` (`user_id`),
  KEY `idx_type_social` (`client_type`,`social_user_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `social_user_bind`
--

LOCK TABLES `social_user_bind` WRITE;
/*!40000 ALTER TABLE `social_user_bind` DISABLE KEYS */;
/*!40000 ALTER TABLE `social_user_bind` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_config`
--

DROP TABLE IF EXISTS `sys_config`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_config` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `config_id` int NOT NULL AUTO_INCREMENT COMMENT '参数主键',
  `config_name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '参数名称',
  `config_key` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '参数键名',
  `config_value` varchar(500) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '参数键值',
  `config_type` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT 'N' COMMENT '系统内置（Y是 N否）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  PRIMARY KEY (`config_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=5 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_config`
--

LOCK TABLES `sys_config` WRITE;
/*!40000 ALTER TABLE `sys_config` DISABLE KEYS */;
INSERT INTO `sys_config` VALUES ('2022-01-06 13:39:58','2022-01-06 13:39:58','初始化密码 123456',1,'用户管理-账号初始密码','sys.user.initPassword','123456','Y','',''),('2026-06-19 08:10:22','2026-06-19 08:10:22','',2,'分页挡位-后台管理','pagination_page_sizes_admin','[10,20,30,50,100,200,300,500,1000]','Y','',''),('2026-06-19 08:10:23','2026-06-19 08:10:23','',3,'租户注册-开关','tenant_register_enabled','false','Y','',''),('2026-06-19 08:10:23','2026-06-19 08:10:23','',4,'租户注册-默认套餐编号','tenant_register_package_id','0','Y','','');
/*!40000 ALTER TABLE `sys_config` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_dept`
--

DROP TABLE IF EXISTS `sys_dept`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_dept` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `dept_id` int NOT NULL AUTO_INCREMENT COMMENT '部门id',
  `dept_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '部门名称',
  `order_num` int NOT NULL DEFAULT '0' COMMENT '显示顺序',
  `leader` varchar(20) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '负责人',
  `phone` varchar(11) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '联系电话',
  `email` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '邮箱',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '部门状态（0正常 1停用）',
  `del_flag` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '删除标志（0代表存在 2代表删除）',
  `mpath` varchar(255) COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '树形物化路径（各级祖先ID以点结尾，如 1.3.5.）',
  `parent_dept_id` int DEFAULT NULL COMMENT '父部门ID',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  PRIMARY KEY (`dept_id`) USING BTREE,
  KEY `idx_tenant_id` (`tenant_id`)
) ENGINE=InnoDB AUTO_INCREMENT=7 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_dept`
--

LOCK TABLES `sys_dept` WRITE;
/*!40000 ALTER TABLE `sys_dept` DISABLE KEYS */;
INSERT INTO `sys_dept` VALUES ('2021-12-29 16:36:06','2022-01-06 13:39:00','',1,'qadmin总部',1,'qadmin','13800138000','admin@example.com','0','0','1.',NULL,'','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',2,'研发部',1,'张三','13800138001','dev@example.com','0','0','1.2.',1,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',3,'市场部',2,'王五','13800138002','market@example.com','0','0','1.3.',1,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',4,'前端组',1,'张三','13800138003','fe@example.com','0','0','1.2.4.',2,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',5,'后端组',2,'李四','13800138004','be@example.com','0','0','1.2.5.',2,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',6,'财务部',3,'赵六','13800138005','finance@example.com','0','0','1.6.',1,'admin','',0);
/*!40000 ALTER TABLE `sys_dept` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_dict_data`
--

DROP TABLE IF EXISTS `sys_dict_data`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_dict_data` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `dict_data` int NOT NULL AUTO_INCREMENT COMMENT '字典编码',
  `dict_sort` int NOT NULL DEFAULT '0' COMMENT '字典排序',
  `dict_label` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '字典标签',
  `dict_value` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '字典键值',
  `css_class` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '样式属性（其他样式扩展）',
  `list_class` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '表格回显样式',
  `is_default` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT 'N' COMMENT '是否默认（Y是 N否）',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `dict_type_dict_id` int DEFAULT NULL COMMENT '字典类型ID',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  PRIMARY KEY (`dict_data`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=29 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_dict_data`
--

LOCK TABLES `sys_dict_data` WRITE;
/*!40000 ALTER TABLE `sys_dict_data` DISABLE KEYS */;
INSERT INTO `sys_dict_data` VALUES ('2022-01-06 17:22:29','2022-01-06 17:22:29','正常状态',1,1,'正常','0',NULL,'primary','N','0',1,'',''),('2022-01-06 17:22:47','2022-01-06 17:22:47','停用状态',2,2,'停用','1',NULL,'danger','N','0',1,'',''),('2022-01-06 17:23:11','2022-01-06 17:23:11','系统默认是',3,1,'是','Y',NULL,'primary','N','0',2,'',''),('2022-01-06 17:23:28','2022-01-06 17:23:28','系统默认否',4,2,'否','N',NULL,'danger','N','0',2,'',''),('2022-01-06 17:23:53','2022-01-06 17:23:53','通知',5,1,'通知','1',NULL,'warning','N','0',3,'',''),('2022-01-06 17:24:48','2022-01-06 17:24:48','公告',6,2,'公告','2',NULL,'success','N','0',3,'',''),('2022-01-06 17:25:17','2022-01-06 17:25:17','正常状态',7,1,'正常','0',NULL,'primary','N','0',4,'',''),('2022-01-06 17:25:32','2022-01-06 17:25:32','关闭状态',8,2,'关闭','1',NULL,'danger','N','0',4,'',''),('2022-01-06 17:26:13','2022-01-06 17:26:13','显示菜单',9,1,'显示','0',NULL,'primary','N','0',5,'',''),('2022-01-06 17:26:29','2022-01-06 17:26:29','隐藏菜单',10,2,'隐藏','1',NULL,'danger','N','0',5,'',''),('2022-01-06 17:26:54','2022-01-06 17:26:54','性别男',11,1,'男','0',NULL,'default','N','0',6,'',''),('2022-01-06 17:27:09','2022-01-06 17:27:09','',12,2,'女','1',NULL,'default','N','0',6,'',''),('2022-01-06 17:27:27','2022-01-06 17:27:27','',13,3,'未知','2',NULL,'default','N','0',6,'',''),('2022-01-06 17:28:03','2022-01-06 17:28:03','其他操作',14,1,'其他','1','','default','N','0',7,'',''),('2022-01-06 17:28:17','2022-01-06 17:28:17','插入操作',15,2,'插入','2',NULL,'primary','N','0',7,'',''),('2022-01-06 17:28:32','2022-01-06 17:28:32','更新操作',16,3,'更新','3',NULL,'success','N','0',7,'',''),('2022-01-06 17:28:47','2022-01-06 17:28:47','删除操作',17,4,'删除','4',NULL,'danger','N','0',7,'',''),('2022-01-06 17:29:03','2022-01-06 17:29:03','授权操作',18,5,'授权','5',NULL,'info','N','0',7,'',''),('2022-01-06 17:29:18','2022-01-06 17:29:18','导出操作',19,6,'导出','6',NULL,'primary','N','0',7,'',''),('2022-01-06 17:29:32','2022-01-06 17:29:32','导入操作',20,7,'导入','7',NULL,'success','N','0',7,'',''),('2022-01-06 17:29:48','2022-01-06 17:29:48','强退操作',21,8,'强退','8',NULL,'info','N','0',7,'',''),('2022-01-06 17:30:06','2022-01-06 17:30:06','清除操作',22,9,'清除','9',NULL,'danger','N','0',7,'',''),('2022-01-06 17:30:29','2022-01-06 17:30:29','正常状态',23,1,'成功','0',NULL,'primary','N','0',8,'',''),('2022-01-06 17:30:44','2022-01-06 17:30:57','停用状态',24,2,'失败','1',NULL,'danger','N','0',8,'',''),('2022-01-06 17:31:20','2022-01-06 17:31:20','正常状态',25,1,'正常','0',NULL,'primary','N','0',9,'',''),('2022-01-06 17:31:34','2022-01-06 17:31:34','停用状态',26,2,'暂停','1',NULL,'danger','N','0',9,'',''),('2022-01-06 17:31:55','2022-01-06 17:31:55','默认分组',27,1,'默认','DEFAULT',NULL,'default','N','0',10,'',''),('2022-01-06 17:32:12','2022-01-06 17:32:12','系统分组',28,2,'系统','SYSTEM',NULL,'default','N','0',10,'','');
/*!40000 ALTER TABLE `sys_dict_data` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_dict_type`
--

DROP TABLE IF EXISTS `sys_dict_type`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_dict_type` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `dict_id` int NOT NULL AUTO_INCREMENT COMMENT '字典类型ID',
  `dict_name` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '字典名称',
  `dict_type` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '字典类型',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1停用）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  PRIMARY KEY (`dict_id`) USING BTREE,
  UNIQUE KEY `uk_dict_type` (`dict_type`)
) ENGINE=InnoDB AUTO_INCREMENT=11 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_dict_type`
--

LOCK TABLES `sys_dict_type` WRITE;
/*!40000 ALTER TABLE `sys_dict_type` DISABLE KEYS */;
INSERT INTO `sys_dict_type` VALUES ('2022-01-06 17:19:33','2022-01-06 17:19:33','系统开关列表',1,'系统开关','sys_normal_disable','0','',''),('2022-01-06 17:19:56','2022-01-06 17:19:56','系统是否列表',2,'系统是否','sys_yes_no','0','',''),('2022-01-06 17:20:09','2022-01-06 17:20:09','通知类型列表',3,'通知类型','sys_notice_type','0','',''),('2022-01-06 17:20:20','2022-01-06 17:20:20','通知状态列表',4,'通知状态','sys_notice_status','0','',''),('2022-01-06 17:20:43','2022-01-06 17:20:43','菜单状态列表',5,'菜单状态','sys_show_hide','0','',''),('2022-01-06 17:20:58','2022-01-06 17:20:58','用户性别列表',6,'用户性别','sys_user_sex','0','',''),('2022-01-06 17:21:17','2022-01-06 17:21:17','操作类型列表',7,'操作类型','sys_oper_type','0','',''),('2022-01-06 17:21:34','2022-01-06 17:21:34','登录状态列表',8,'系统状态','sys_common_status','0','',''),('2022-01-06 17:21:50','2022-01-06 17:21:50','任务状态列表',9,'任务状态','sys_job_status','0','',''),('2022-01-06 17:22:00','2022-01-06 17:22:00','任务分组列表',10,'任务分组','sys_job_group','0','','');
/*!40000 ALTER TABLE `sys_dict_type` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_job`
--

DROP TABLE IF EXISTS `sys_job`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_job` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `job_id` int NOT NULL AUTO_INCREMENT COMMENT '任务ID',
  `job_name` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '任务名称',
  `job_group` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT 'DEFAULT' COMMENT '任务组名',
  `invoke_target` varchar(225) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '调用目标字符串',
  `cron_expression` varchar(225) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT 'cron执行表达式',
  `misfire_policy` varchar(20) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '3' COMMENT '计划执行错误策略（1立即执行 2执行一次 3放弃执行）',
  `concurrent` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '1' COMMENT '是否并发执行（0允许 1禁止）',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '状态（0正常 1暂停）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_scope` char(1) COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '租户范围（0系统级忽略租户 1按租户遍历）',
  PRIMARY KEY (`job_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=2 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_job`
--

LOCK TABLES `sys_job` WRITE;
/*!40000 ALTER TABLE `sys_job` DISABLE KEYS */;
INSERT INTO `sys_job` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','内置演示任务，handler 已注册，可手动执行验证',1,'演示任务','DEFAULT','demo','0 0 2 * * *','3','1','0','admin','','0'),('2026-06-25 08:00:00','2026-06-25 08:00:00','暂停状态演示',2,'暂停任务(演示)','SYSTEM','demo','0 30 * * * *','3','1','1','admin','','0');
/*!40000 ALTER TABLE `sys_job` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_menu`
--

DROP TABLE IF EXISTS `sys_menu`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_menu` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `menu_id` int NOT NULL AUTO_INCREMENT COMMENT '菜单ID',
  `menu_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '菜单名称',
  `order_num` int NOT NULL COMMENT '显示顺序',
  `path` varchar(200) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '路由地址',
  `component` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '组件路径',
  `query` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '路由参数',
  `is_frame` int NOT NULL DEFAULT '1' COMMENT '是否为外链（0是 1否）',
  `menu_type` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '菜单类型（M目录 C菜单 F按钮）',
  `visible` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '菜单状态（0显示 1隐藏）',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '菜单状态（0正常 1停用）',
  `perms` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '权限标识',
  `icon` char(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '#' COMMENT '菜单图标',
  `mpath` varchar(255) COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '树形物化路径（各级祖先ID以点结尾，如 1.3.5.）',
  `parent_menu_id` int DEFAULT NULL COMMENT '父菜单ID',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `is_cache` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '是否缓存（0缓存 1不缓存）',
  PRIMARY KEY (`menu_id`) USING BTREE
) ENGINE=InnoDB AUTO_INCREMENT=9904 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_menu`
--

LOCK TABLES `sys_menu` WRITE;
/*!40000 ALTER TABLE `sys_menu` DISABLE KEYS */;
INSERT INTO `sys_menu` VALUES ('2021-12-22 10:43:24','2021-12-22 10:43:24','',1,'系统管理',1,'system',NULL,NULL,1,'M','0','0',NULL,'system','1.',NULL,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',2,'系统监控',2,'monitor',NULL,NULL,1,'M','0','0',NULL,'monitor','2.',NULL,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',4,'用户管理',1,'user','system/user/index',NULL,1,'C','0','0','system:user:list','user','1.4.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',5,'角色管理',2,'role','system/role/index',NULL,1,'C','0','0','system:role:list','peoples','1.5.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',6,'菜单管理',3,'menu','system/menu/index',NULL,1,'C','0','0','system:menu:list','tree-table','1.6.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',7,'部门管理',4,'dept','system/dept/index',NULL,1,'C','0','0','system:dept:list','tree','1.7.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',8,'岗位管理',5,'post','system/post/index',NULL,1,'C','0','0','system:post:list','post','1.8.',1,'','','0'),('2021-12-22 10:43:24','2021-12-29 15:06:18','',9,'字典管理',6,'dict','system/dict/index',NULL,1,'C','0','0','system:dict:list','dict','1.9.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',10,'参数设置',7,'config','system/config/index',NULL,1,'C','0','0','system:config:list','edit','1.10.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',11,'通知公告',8,'notice','system/notice/index',NULL,1,'C','0','0','system:notice:list','message','1.11.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',12,'日志管理',9,'log',NULL,NULL,1,'M','0','0',NULL,'log','1.12.',1,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',13,'操作日志',1,'operlog','monitor/operlog/index',NULL,1,'C','0','0','monitor:operlog:list','form','1.12.13.',12,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',14,'登录日志',2,'logininfor','monitor/logininfor/index',NULL,1,'C','0','0','monitor:logininfor:list','logininfor','1.12.14.',12,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',15,'用户查询',1,'',NULL,NULL,1,'F','0','0','system:user:query','#','1.4.15.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',16,'用户新增',2,'',NULL,NULL,1,'F','0','0','system:user:add','#','1.4.16.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',17,'用户修改',3,'',NULL,NULL,1,'F','0','0','system:user:edit','#','1.4.17.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',18,'用户删除',4,'',NULL,NULL,1,'F','0','0','system:user:remove','#','1.4.18.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',19,'用户导出',5,'',NULL,NULL,1,'F','0','0','system:user:export','#','1.4.19.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',20,'用户导入',6,'',NULL,NULL,1,'F','0','0','system:user:import','#','1.4.20.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',21,'重置密码',7,'',NULL,NULL,1,'F','0','0','system:user:resetPwd','#','1.4.21.',4,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',22,'角色查询',1,'',NULL,NULL,1,'F','0','0','system:role:query','#','1.5.22.',5,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',23,'角色新增',2,'',NULL,NULL,1,'F','0','0','system:role:add','#','1.5.23.',5,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',24,'角色修改',3,'',NULL,NULL,1,'F','0','0','system:role:edit','#','1.5.24.',5,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',25,'角色删除',4,'',NULL,NULL,1,'F','0','0','system:role:remove','#','1.5.25.',5,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',26,'菜单查询',1,'',NULL,NULL,1,'F','0','0','system:menu:query','#','1.6.26.',6,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',27,'菜单新增',2,'',NULL,NULL,1,'F','0','0','system:menu:add','#','1.6.27.',6,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',28,'菜单修改',3,'',NULL,NULL,1,'F','0','0','system:menu:edit','#','1.6.28.',6,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',29,'菜单删除',4,'',NULL,NULL,1,'F','0','0','system:menu:remove','#','1.6.29.',6,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',30,'部门查询',1,'',NULL,NULL,1,'F','0','0','system:dept:query','#','1.7.30.',7,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',31,'部门新增',2,'',NULL,NULL,1,'F','0','0','system:dept:add','#','1.7.31.',7,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',32,'部门修改',3,'',NULL,NULL,1,'F','0','0','system:dept:edit','#','1.7.32.',7,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',33,'部门删除',4,'',NULL,NULL,1,'F','0','0','system:dept:remove','#','1.7.33.',7,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',34,'公告新增',2,'',NULL,NULL,1,'F','0','0','system:notice:add','#','1.11.34.',11,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',35,'公告查询',1,'',NULL,NULL,1,'F','0','0','system:notice:query','#','1.11.35.',11,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',36,'公告修改',3,'',NULL,NULL,1,'F','0','0','system:notice:edit','#','1.11.36.',11,'','','0'),('2021-12-22 10:43:24','2021-12-22 10:43:24','',37,'公告删除',4,'',NULL,NULL,1,'F','0','0','system:notice:remove','#','1.11.37.',11,'','','0'),('2021-12-22 13:42:28','2021-12-22 13:42:28','',38,'岗位查询',1,'',NULL,NULL,1,'F','0','0','system:post:query','#','1.8.38.',8,'','','0'),('2021-12-22 13:42:50','2021-12-22 13:42:49','',39,'岗位新增',2,'',NULL,NULL,1,'F','0','0','system:post:add','#','1.8.39.',8,'','','0'),('2021-12-22 13:43:09','2021-12-22 13:43:08','',40,'岗位修改',3,'',NULL,NULL,1,'F','0','0','system:post:edit','#','1.8.40.',8,'','','0'),('2021-12-22 13:43:43','2021-12-22 13:43:42','',41,'岗位删除',4,'',NULL,NULL,1,'F','0','0','system:post:remove','#','1.8.41.',8,'','','0'),('2021-12-22 13:45:04','2021-12-22 13:45:04','',42,'岗位导出',5,'',NULL,NULL,1,'F','0','0','system:post:export','#','1.8.42.',8,'','','0'),('2021-12-23 21:10:14','2021-12-23 21:10:14','',43,'在线用户',1,'online','monitor/online/index',NULL,1,'C','0','0','monitor:online:list','online','2.43.',2,'','','0'),('2021-12-24 11:53:24','2021-12-24 11:53:23','',46,'定时任务',2,'job','monitor/job/index',NULL,1,'C','0','0','monitor:job:list','job','2.46.',2,'','','0'),('2021-12-29 14:58:27','2021-12-29 14:58:27','',49,'字典查询',1,'',NULL,NULL,1,'F','0','0','system:dict:query','#','1.9.49.',9,'','','0'),('2021-12-29 14:59:15','2021-12-29 14:59:15','',50,'字典新增',2,'',NULL,NULL,1,'F','0','0','system:dict:add','#','1.9.50.',9,'','','0'),('2021-12-29 15:01:08','2021-12-29 15:01:07','',51,'字典修改',3,'',NULL,NULL,1,'F','0','0','system:dict:edit','#','1.9.51.',9,'','','0'),('2021-12-29 15:03:37','2021-12-29 15:03:36','',52,'字典删除',4,'',NULL,NULL,1,'F','0','0','system:dict:remove','#','1.9.52.',9,'','','0'),('2021-12-29 15:06:54','2021-12-29 15:06:53','',53,'字典导出',5,'',NULL,NULL,1,'F','0','0','system:dict:export','#','1.9.53.',9,'','','0'),('2021-12-29 15:07:37','2021-12-29 15:07:37','',54,'参数查询',1,'',NULL,NULL,1,'F','0','0','system:config:query','#','1.10.54.',10,'','','0'),('2021-12-29 15:15:51','2021-12-29 15:15:50','',55,'参数新增',2,'',NULL,NULL,1,'F','0','0','system:config:add','#','1.10.55.',10,'','','0'),('2021-12-29 15:29:36','2021-12-29 15:29:36','',56,'参数修改',3,'',NULL,NULL,1,'F','0','0','system:config:edit','#','1.10.56.',10,'','','0'),('2021-12-29 15:30:05','2021-12-29 15:30:04','',57,'参数删除',4,'',NULL,NULL,1,'F','0','0','system:config:remove','#','1.10.57.',10,'','','0'),('2021-12-29 15:30:33','2021-12-29 15:30:32','',58,'参数导出',5,'',NULL,NULL,1,'F','0','0','system:config:export','#','1.10.58.',10,'','','0'),('2021-12-29 15:31:40','2021-12-29 15:31:40','',59,'操作查询',1,'',NULL,NULL,1,'F','0','0','monitor:operlog:query','#','1.12.13.59.',13,'','','0'),('2021-12-29 15:33:25','2021-12-29 15:33:25','',60,'操作删除',2,'',NULL,NULL,1,'F','0','0','monitor:operlog:remove','#','1.12.13.60.',13,'','','0'),('2021-12-29 15:33:58','2021-12-29 15:33:57','',61,'日志导出',4,'',NULL,NULL,1,'F','0','0','monitor:operlog:export','#','1.12.13.61.',13,'','','0'),('2021-12-29 15:34:24','2021-12-29 15:34:24','',62,'登录查询',1,'',NULL,NULL,1,'F','0','0','monitor:logininfor:query','#','1.12.14.62.',14,'','','0'),('2021-12-29 15:34:36','2021-12-29 15:34:36','',63,'登录删除',2,'',NULL,NULL,1,'F','0','0','monitor:logininfor:remove','#','1.12.14.63.',14,'','','0'),('2021-12-29 15:34:46','2021-12-29 15:34:46','',64,'日志导出',3,'',NULL,NULL,1,'F','0','0','monitor:logininfor:export','#','1.12.14.64.',14,'','','0'),('2021-12-29 15:35:26','2021-12-29 15:35:26','',65,'在线查询',1,'',NULL,NULL,1,'F','0','0','monitor:online:query','#','2.43.65.',43,'','','0'),('2021-12-29 15:35:40','2021-12-29 15:35:40','',66,'批量强退',2,'',NULL,NULL,1,'F','0','0','monitor:online:batchLogout','#','2.43.66.',43,'','','0'),('2021-12-29 15:35:51','2021-12-29 15:35:50','',67,'单条强退',3,'',NULL,NULL,1,'F','0','0','monitor:online:forceLogout','#','2.43.67.',43,'','','0'),('2021-12-29 15:36:13','2021-12-29 15:36:12','',68,'任务查询',1,'',NULL,NULL,1,'F','0','0','monitor:job:query','#','2.46.68.',46,'','','0'),('2021-12-29 15:36:25','2021-12-29 15:36:25','',69,'任务新增',2,'',NULL,NULL,1,'F','0','0','monitor:job:add','#','2.46.69.',46,'','','0'),('2021-12-29 15:36:36','2021-12-29 15:36:36','',70,'任务修改',3,'',NULL,NULL,1,'F','0','0','	 monitor:job:edit','#','2.46.70.',46,'','','0'),('2021-12-29 15:36:48','2021-12-29 15:37:14','',71,'任务删除',4,'',NULL,NULL,1,'F','0','0','monitor:job:remove','#','2.46.71.',46,'','','0'),('2021-12-29 15:36:58','2021-12-29 15:37:18','',72,'状态修改',5,'',NULL,NULL,1,'F','0','0','monitor:job:changeStatus','#','2.46.72.',46,'','','0'),('2021-12-29 15:37:31','2021-12-29 15:37:31','',73,'任务导出',7,'',NULL,NULL,1,'F','0','0','monitor:job:export','#','2.46.73.',46,'','','0'),('2024-11-15 10:48:42','2024-11-15 10:53:36','',74,'业务管理',13,'biz',NULL,NULL,1,'M','0','0',NULL,'guide','74.',NULL,'admin','admin','0'),('2024-11-15 10:52:27','2024-11-15 10:53:51','',75,'导航管理',1,'nav','biz/nav/index',NULL,1,'C','0','0','biz:nav:list','tab','74.75.',74,'admin','admin','0'),('2026-06-14 00:00:00','2026-06-14 00:00:00','',76,'缓存监控',5,'cache','monitor/cache/index',NULL,1,'C','0','0','monitor:cache:list','redis','2.76.',2,'','','0'),('2026-06-14 00:00:00','2026-06-14 00:00:00','',77,'缓存列表',6,'cacheList','monitor/cache/list',NULL,1,'C','0','0','monitor:cache:list','redis-list','2.77.',2,'','','0'),('2026-06-15 00:00:00','2026-06-15 00:00:00','',78,'缓存清理',1,'',NULL,NULL,1,'F','0','0','monitor:cache:remove','#','2.76.78.',76,'','','0'),('2026-06-16 00:00:00','2026-06-16 00:00:00','',79,'资源监控',7,'resource','monitor/resource/index',NULL,1,'C','0','0','monitor:resource:list','druid','2.79.',2,'','','0'),('2026-06-16 00:00:00','2026-06-16 00:00:00','',80,'性能诊断',8,'diagnostics','monitor/diagnostics/index',NULL,1,'C','0','0','monitor:diagnostics:list','dashboard','2.80.',2,'','','0'),('2026-06-19 00:00:00','2026-06-19 00:00:00','',90,'首页面板',1,'',NULL,NULL,1,'F','0','0','monitor:dashboard:query','#','2.90.',2,'','','0'),('2026-06-19 00:00:00','2026-06-19 00:00:00','',91,'角色导出',6,'',NULL,NULL,1,'F','0','0','system:role:export','#','1.5.91.',5,'','','0'),('2026-06-19 00:00:00','2026-06-19 00:00:00','',92,'导航新增',1,'',NULL,NULL,1,'F','0','0','biz:nav:add','#','74.75.92.',75,'','','0'),('2026-06-19 00:00:00','2026-06-19 00:00:00','',93,'导航修改',2,'',NULL,NULL,1,'F','0','0','biz:nav:edit','#','74.75.93.',75,'','','0'),('2026-06-19 00:00:00','2026-06-19 00:00:00','',94,'导航删除',3,'',NULL,NULL,1,'F','0','0','biz:nav:remove','#','74.75.94.',75,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',95,'租户管理',10,'tenant','system/tenant/index',NULL,1,'C','0','0','system:tenant:query','peoples','1.95.',1,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',96,'租户查询',1,'',NULL,NULL,1,'F','0','0','system:tenant:query','#','1.95.96.',95,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',97,'租户新增',2,'',NULL,NULL,1,'F','0','0','system:tenant:add','#','1.95.97.',95,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',98,'租户修改',3,'',NULL,NULL,1,'F','0','0','system:tenant:edit','#','1.95.98.',95,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',99,'租户删除',4,'',NULL,NULL,1,'F','0','0','system:tenant:remove','#','1.95.99.',95,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',100,'租户套餐',11,'tenant-package','system/tenant_package/index',NULL,1,'C','0','0','system:tenant:query','component','1.100.',1,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',101,'套餐查询',1,'',NULL,NULL,1,'F','0','0','system:tenant:query','#','1.100.101.',100,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',102,'套餐新增',2,'',NULL,NULL,1,'F','0','0','system:tenant:add','#','1.100.102.',100,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',103,'套餐修改',3,'',NULL,NULL,1,'F','0','0','system:tenant:edit','#','1.100.103.',100,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',104,'套餐删除',4,'',NULL,NULL,1,'F','0','0','system:tenant:remove','#','1.100.104.',100,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2000,'基础设施',11,'infra',NULL,NULL,1,'M','0','0',NULL,'monitor','2000.',NULL,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2001,'敏感词',20,'sensitive-word','system/sensitive_word/index',NULL,1,'C','0','0','system:sensitive-word:query','eye-open','1.2001.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2002,'敏感词新增',1,'',NULL,NULL,1,'F','0','0','system:sensitive-word:add','#','1.2001.2002.',2001,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2003,'敏感词修改',2,'',NULL,NULL,1,'F','0','0','system:sensitive-word:edit','#','1.2001.2003.',2001,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2004,'敏感词删除',3,'',NULL,NULL,1,'F','0','0','system:sensitive-word:remove','#','1.2001.2004.',2001,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2010,'站内信模板',21,'notify-template','system/notify_template/index',NULL,1,'C','0','0','system:notify-template:query','message','1.2010.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2011,'模板新增',1,'',NULL,NULL,1,'F','0','0','system:notify-template:add','#','1.2010.2011.',2010,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2012,'模板修改',2,'',NULL,NULL,1,'F','0','0','system:notify-template:edit','#','1.2010.2012.',2010,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2013,'模板删除',3,'',NULL,NULL,1,'F','0','0','system:notify-template:remove','#','1.2010.2013.',2010,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2015,'我的消息',22,'notify-message','system/notify_message/index',NULL,1,'C','0','0',NULL,'email','1.2015.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2020,'短信渠道',23,'sms-channel','system/sms_channel/index',NULL,1,'C','0','0','system:sms-channel:query','phone','1.2020.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2021,'渠道新增',1,'',NULL,NULL,1,'F','0','0','system:sms-channel:add','#','1.2020.2021.',2020,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2022,'渠道修改',2,'',NULL,NULL,1,'F','0','0','system:sms-channel:edit','#','1.2020.2022.',2020,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2023,'渠道删除',3,'',NULL,NULL,1,'F','0','0','system:sms-channel:remove','#','1.2020.2023.',2020,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2025,'短信模板',24,'sms-template','system/sms_template/index',NULL,1,'C','0','0','system:sms-template:query','message','1.2025.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2026,'模板新增',1,'',NULL,NULL,1,'F','0','0','system:sms-template:add','#','1.2025.2026.',2025,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2027,'模板修改',2,'',NULL,NULL,1,'F','0','0','system:sms-template:edit','#','1.2025.2027.',2025,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2028,'模板删除',3,'',NULL,NULL,1,'F','0','0','system:sms-template:remove','#','1.2025.2028.',2025,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2030,'短信日志',25,'sms-log','system/sms_log/index',NULL,1,'C','0','0','system:sms-log:query','log','1.2030.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2035,'邮箱账号',26,'mail-account','system/mail_account/index',NULL,1,'C','0','0','system:mail-account:query','email','1.2035.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2036,'账号新增',1,'',NULL,NULL,1,'F','0','0','system:mail-account:add','#','1.2035.2036.',2035,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2037,'账号修改',2,'',NULL,NULL,1,'F','0','0','system:mail-account:edit','#','1.2035.2037.',2035,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2038,'账号删除',3,'',NULL,NULL,1,'F','0','0','system:mail-account:remove','#','1.2035.2038.',2035,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2040,'邮件模板',27,'mail-template','system/mail_template/index',NULL,1,'C','0','0','system:mail-template:query','message','1.2040.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2041,'模板新增',1,'',NULL,NULL,1,'F','0','0','system:mail-template:add','#','1.2040.2041.',2040,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2042,'模板修改',2,'',NULL,NULL,1,'F','0','0','system:mail-template:edit','#','1.2040.2042.',2040,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2043,'模板删除',3,'',NULL,NULL,1,'F','0','0','system:mail-template:remove','#','1.2040.2043.',2040,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2045,'邮件日志',28,'mail-log','system/mail_log/index',NULL,1,'C','0','0','system:mail-log:query','log','1.2045.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2050,'社交客户端',29,'social-client','system/social_client/index',NULL,1,'C','0','0','system:social-client:query','peoples','1.2050.',1,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2051,'客户端新增',1,'',NULL,NULL,1,'F','0','0','system:social-client:add','#','1.2050.2051.',2050,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2052,'客户端修改',2,'',NULL,NULL,1,'F','0','0','system:social-client:edit','#','1.2050.2052.',2050,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2053,'客户端删除',3,'',NULL,NULL,1,'F','0','0','system:social-client:remove','#','1.2050.2053.',2050,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2060,'文件列表',1,'file','infra/file/index',NULL,1,'C','0','0','infra:file:query','upload','2000.2060.',2000,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2061,'文件上传',1,'',NULL,NULL,1,'F','0','0','infra:file:add','#','2000.2060.2061.',2060,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2062,'文件删除',2,'',NULL,NULL,1,'F','0','0','infra:file:remove','#','2000.2060.2062.',2060,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2065,'存储配置',2,'file-config','infra/file_config/index',NULL,1,'C','0','0','infra:file-config:query','edit','2000.2065.',2000,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2066,'配置新增',1,'',NULL,NULL,1,'F','0','0','infra:file-config:add','#','2000.2065.2066.',2065,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2067,'配置修改',2,'',NULL,NULL,1,'F','0','0','infra:file-config:edit','#','2000.2065.2067.',2065,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2068,'配置删除',3,'',NULL,NULL,1,'F','0','0','infra:file-config:remove','#','2000.2065.2068.',2065,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2070,'访问日志',3,'api-access-log','infra/api_access_log/index',NULL,1,'C','0','0','infra:api-access-log:query','log','2000.2070.',2000,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2071,'日志清空',1,'',NULL,NULL,1,'F','0','0','infra:api-access-log:remove','#','2000.2070.2071.',2070,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2075,'错误日志',4,'api-error-log','infra/api_error_log/index',NULL,1,'C','0','0','infra:api-error-log:query','bug','2000.2075.',2000,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2076,'错误处理',1,'',NULL,NULL,1,'F','0','0','infra:api-error-log:edit','#','2000.2075.2076.',2075,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2100,'系统工具',12,'tool',NULL,NULL,1,'M','0','0',NULL,'tool','2100.',NULL,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2101,'代码生成',1,'gen','tool/gen/index',NULL,1,'C','0','0','tool:gen:list','code','2100.2101.',2100,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2102,'生成查询',1,'',NULL,NULL,1,'F','0','0','tool:gen:query','#','2100.2101.2102.',2101,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2103,'生成导入',2,'',NULL,NULL,1,'F','0','0','tool:gen:import','#','2100.2101.2103.',2101,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2104,'生成修改',3,'',NULL,NULL,1,'F','0','0','tool:gen:edit','#','2100.2101.2104.',2101,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2105,'生成删除',4,'',NULL,NULL,1,'F','0','0','tool:gen:remove','#','2100.2101.2105.',2101,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2106,'预览代码',5,'',NULL,NULL,1,'F','0','0','tool:gen:preview','#','2100.2101.2106.',2101,'','','0'),('2026-06-19 08:10:24','2026-06-19 08:10:24','',2107,'生成代码',6,'',NULL,NULL,1,'F','0','0','tool:gen:code','#','2100.2101.2107.',2101,'','','0'),('2026-06-20 09:26:57','2026-06-20 09:26:57','',2110,'代理池',2,'proxy_pool','biz/proxy_pool/index',NULL,1,'C','0','0','biz:proxy:list','guide','74.2110.',74,'admin','admin','0'),('2026-06-20 09:26:57','2026-06-20 09:26:57','',2111,'代理池新增',1,'',NULL,NULL,1,'F','0','0','biz:proxy:add','#','74.2110.2111.',2110,'admin','admin','0'),('2026-06-20 09:26:57','2026-06-20 09:26:57','',2112,'代理池修改',2,'',NULL,NULL,1,'F','0','0','biz:proxy:edit','#','74.2110.2112.',2110,'admin','admin','0'),('2026-06-20 09:26:57','2026-06-20 09:26:57','',2113,'代理池删除',3,'',NULL,NULL,1,'F','0','0','biz:proxy:remove','#','74.2110.2113.',2110,'admin','admin','0'),('2026-06-23 10:52:15','2026-06-23 10:52:15','',9900,'随言',3,'isay','biz/isay/index',NULL,1,'C','0','0','biz:isay:query','edit','74.9900.',74,'admin','admin','0'),('2026-06-23 10:52:15','2026-06-23 10:52:15','',9901,'随言新增',1,'',NULL,NULL,1,'F','0','0','biz:isay:add','#','74.9900.9901.',9900,'admin','admin','0'),('2026-06-23 10:52:15','2026-06-23 10:52:15','',9902,'随言编辑',2,'',NULL,NULL,1,'F','0','0','biz:isay:edit','#','74.9900.9902.',9900,'admin','admin','0'),('2026-06-23 10:52:15','2026-06-23 10:52:15','',9903,'随言删除',3,'',NULL,NULL,1,'F','0','0','biz:isay:remove','#','74.9900.9903.',9900,'admin','admin','0'),('2026-06-25 08:00:00','2026-06-25 08:00:00','',108,'服务监控',1,'',NULL,NULL,1,'F','0','0','monitor:server:query','#','2.80.108.',80,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',105,'ClickHouse',9,'clickhouse','monitor/clickhouse/index',NULL,1,'C','0','0','monitor:clickhouse:list','server','2.105.',2,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',106,'CH查看',1,'',NULL,NULL,1,'F','0','0','monitor:clickhouse:list','#','2.105.106.',105,'','','0'),('2026-06-23 16:00:00','2026-06-23 16:00:00','',107,'CH执行DDL',2,'',NULL,NULL,1,'F','0','0','monitor:clickhouse:ddl','#','2.105.107.',105,'','','0');
/*!40000 ALTER TABLE `sys_menu` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_notice`
--

DROP TABLE IF EXISTS `sys_notice`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_notice` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `notice_id` int NOT NULL AUTO_INCREMENT COMMENT '公告id',
  `notice_title` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '公告标题',
  `notice_type` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '公告类型（1通知 2公告）',
  `notice_content` longtext CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci COMMENT '公告内容',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '公告状态（0正常 1关闭）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  PRIMARY KEY (`notice_id`) USING BTREE,
  KEY `idx_tenant_id` (`tenant_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_notice`
--

LOCK TABLES `sys_notice` WRITE;
/*!40000 ALTER TABLE `sys_notice` DISABLE KEYS */;
INSERT INTO `sys_notice` VALUES ('2026-06-25 08:00:00','2026-06-25 08:00:00','',1,'系统升级维护通知','1','<p>尊敬的用户：</p><p>系统将于 <strong>2026 年 7 月 1 日 02:00-04:00</strong> 进行版本升级维护，届时系统将暂停服务。请提前保存好工作内容。</p><p>给您带来的不便，敬请谅解。</p>','0','admin','',0),('2026-06-25 08:00:00','2026-06-25 08:00:00','',2,'关于加强账号安全的公告','2','<p>为保障系统安全，现对账号安全策略做如下调整：</p><ol><li>连续 5 次密码错误将锁定账号 30 分钟</li><li>超过 90 天未修改密码将收到提醒</li><li>新设备登录需进行二次验证</li></ol><p>请各位用户积极配合。</p>','0','admin','',0),('2026-06-25 08:00:00','2026-06-25 08:00:00','',3,'新功能上线：导航管理','1','<p>导航管理功能已正式上线，主要特性：</p><ul><li>自定义分类和网站收藏</li><li>支持拖拽排序</li><li>一键导入/导出</li></ul><p>前往 <strong>业务管理 - 导航管理</strong> 体验。</p>','0','admin','',0),('2026-06-25 08:00:00','2026-06-25 08:00:00','',4,'国庆放假安排','2','<p>根据国务院办公厅通知，国庆节放假安排如下：10 月 1 日至 7 日放假调休，共 7 天。节日期间如遇紧急问题，请联系值班人员。</p>','1','admin','',0);
/*!40000 ALTER TABLE `sys_notice` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_post`
--

DROP TABLE IF EXISTS `sys_post`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_post` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `post_id` int NOT NULL AUTO_INCREMENT COMMENT '岗位ID',
  `post_code` varchar(64) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '岗位编码',
  `post_name` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '岗位名称',
  `post_sort` int NOT NULL COMMENT '显示顺序',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '状态（0正常 1停用）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  PRIMARY KEY (`post_id`) USING BTREE,
  UNIQUE KEY `uk_post_code` (`post_code`),
  KEY `idx_tenant_id` (`tenant_id`)
) ENGINE=InnoDB AUTO_INCREMENT=5 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_post`
--

LOCK TABLES `sys_post` WRITE;
/*!40000 ALTER TABLE `sys_post` DISABLE KEYS */;
INSERT INTO `sys_post` VALUES ('2022-01-06 13:39:29','2024-11-15 16:20:50','',1,'ceo','董事长',1,'0','','admin',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',2,'cto','技术总监',2,'0','admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',3,'pm','产品经理',3,'0','admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','',4,'staff','普通员工',4,'0','admin','',0);
/*!40000 ALTER TABLE `sys_post` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_role`
--

DROP TABLE IF EXISTS `sys_role`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_role` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `role_id` int NOT NULL AUTO_INCREMENT COMMENT '角色ID',
  `role_name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '角色名称',
  `role_key` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '角色权限字符串',
  `role_sort` int NOT NULL COMMENT '显示顺序',
  `data_scope` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '1' COMMENT '数据范围（1：全部数据权限 2：自定数据权限 3：本部门数据权限 4：本部门及以下数据权限 5：仅本人数据权限）',
  `menu_check_strictly` tinyint NOT NULL DEFAULT '1' COMMENT '菜单树选择项是否关联显示',
  `dept_check_strictly` tinyint NOT NULL DEFAULT '1' COMMENT '菜单树选择项是否关联显示',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '角色状态（0正常 1停用）',
  `del_flag` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '删除标志（0代表存在 2代表删除）',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  PRIMARY KEY (`role_id`) USING BTREE,
  KEY `idx_tenant_id` (`tenant_id`)
) ENGINE=InnoDB AUTO_INCREMENT=4 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_role`
--

LOCK TABLES `sys_role` WRITE;
/*!40000 ALTER TABLE `sys_role` DISABLE KEYS */;
INSERT INTO `sys_role` VALUES ('2021-12-29 16:34:08','2022-01-06 13:38:18','',1,'超级管理员','admin',1,'1',0,1,'0','0','','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','可管理用户/部门/岗位/字典/通知等，查看监控和业务模块',2,'普通角色','common',2,'1',1,1,'0','0','admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','仅查看权限，不可增删改',3,'只读角色','readonly',3,'1',1,1,'0','0','admin','',0);
/*!40000 ALTER TABLE `sys_role` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_role_dept`
--

DROP TABLE IF EXISTS `sys_role_dept`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_role_dept` (
  `role_id` int NOT NULL,
  `dept_id` int NOT NULL,
  PRIMARY KEY (`role_id`,`dept_id`),
  KEY `idx_role_id` (`role_id`),
  KEY `idx_dept_id` (`dept_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_role_dept`
--

LOCK TABLES `sys_role_dept` WRITE;
/*!40000 ALTER TABLE `sys_role_dept` DISABLE KEYS */;
/*!40000 ALTER TABLE `sys_role_dept` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_role_menu`
--

DROP TABLE IF EXISTS `sys_role_menu`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_role_menu` (
  `role_id` int NOT NULL,
  `menu_id` int NOT NULL,
  PRIMARY KEY (`role_id`,`menu_id`),
  KEY `idx_role_id` (`role_id`),
  KEY `idx_menu_id` (`menu_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_role_menu`
--

LOCK TABLES `sys_role_menu` WRITE;
/*!40000 ALTER TABLE `sys_role_menu` DISABLE KEYS */;
INSERT INTO `sys_role_menu` VALUES (1,95),(1,96),(1,97),(1,98),(1,99),(1,100),(1,101),(1,102),(1,103),(1,104),(1,105),(1,106),(1,107),(1,2110),(1,2111),(1,2112),(1,2113),(1,9900),(1,9901),(1,9902),(1,9903),(2,1),(2,4),(2,15),(2,16),(2,17),(2,18),(2,19),(2,20),(2,21),(2,7),(2,30),(2,31),(2,32),(2,33),(2,8),(2,38),(2,39),(2,40),(2,41),(2,42),(2,9),(2,49),(2,50),(2,51),(2,52),(2,53),(2,11),(2,34),(2,35),(2,36),(2,37),(2,12),(2,13),(2,59),(2,14),(2,62),(2,2),(2,43),(2,65),(2,46),(2,68),(2,76),(2,77),(2,79),(2,80),(2,90),(2,105),(2,106),(2,74),(2,75),(2,92),(2,93),(2,94),(2,2110),(2,2111),(2,2112),(2,2113),(2,9900),(2,9901),(2,9902),(2,9903),(3,1),(3,4),(3,15),(3,7),(3,30),(3,8),(3,38),(3,9),(3,49),(3,10),(3,54),(3,11),(3,35),(3,12),(3,13),(3,59),(3,14),(3,62),(3,2),(3,43),(3,65),(3,46),(3,68),(3,76),(3,77),(3,79),(3,80),(3,90),(3,105),(3,106),(3,74),(3,75);
/*!40000 ALTER TABLE `sys_role_menu` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_table_size_snapshot`
--

DROP TABLE IF EXISTS `sys_table_size_snapshot`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_table_size_snapshot` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT 'ID',
  `snapshot_at` datetime NOT NULL COMMENT '快照时间',
  `table_name` varchar(128) COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '表名',
  `table_rows` bigint NOT NULL DEFAULT '0' COMMENT '行数',
  `data_size_mb` decimal(12,2) NOT NULL DEFAULT '0.00' COMMENT '数据大小 MB',
  `index_size_mb` decimal(12,2) NOT NULL DEFAULT '0.00' COMMENT '索引大小 MB',
  PRIMARY KEY (`id`),
  KEY `idx_snapshot_at` (`snapshot_at`),
  KEY `idx_table_name` (`table_name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_table_size_snapshot`
--

LOCK TABLES `sys_table_size_snapshot` WRITE;
/*!40000 ALTER TABLE `sys_table_size_snapshot` DISABLE KEYS */;
/*!40000 ALTER TABLE `sys_table_size_snapshot` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_tenant`
--

DROP TABLE IF EXISTS `sys_tenant`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_tenant` (
  `tenant_id` int NOT NULL AUTO_INCREMENT COMMENT '租户编号',
  `name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '租户名',
  `contact_name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '联系人',
  `contact_mobile` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '联系手机',
  `website` varchar(63) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci DEFAULT NULL COMMENT '绑定域名（NULL=未绑定，可多个；非空唯一）',
  `contact_user_id` int DEFAULT NULL COMMENT '联系人的用户编号',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '租户状态（0正常 1停用）',
  `package_id` int NOT NULL DEFAULT '0' COMMENT '租户套餐编号',
  `expire_time` datetime DEFAULT NULL COMMENT '过期时间',
  `account_count` int NOT NULL DEFAULT '0' COMMENT '账号数量',
  `del_flag` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '删除标志（0存在 2删除）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`tenant_id`),
  UNIQUE KEY `uk_website` (`website`),
  KEY `idx_name` (`name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_tenant`
--

LOCK TABLES `sys_tenant` WRITE;
/*!40000 ALTER TABLE `sys_tenant` DISABLE KEYS */;
INSERT INTO `sys_tenant` VALUES (0,'系统租户','平台超管','',NULL,NULL,'0',0,NULL,0,'0','2026-06-19 08:10:23','2026-06-19 08:10:23','','','内置系统租户，平台超管所在'),(1,'演示科技有限公司','张三','13800138001',NULL,NULL,'0',2,'2027-06-26 00:00:00',10,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','标准版套餐演示租户，contact_user_id 留空(种子数据无法模拟真实建租户流程)'),(2,'测试教育集团','李四','13800138002',NULL,NULL,'0',1,NULL,5,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','基础版套餐演示租户'),(3,'已停用租户(演示)','王五','13800138003',NULL,NULL,'1',1,'2026-01-01 00:00:00',3,'0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','已过期且停用的租户演示');
/*!40000 ALTER TABLE `sys_tenant` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_tenant_package`
--

DROP TABLE IF EXISTS `sys_tenant_package`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_tenant_package` (
  `package_id` int NOT NULL AUTO_INCREMENT COMMENT '套餐编号',
  `name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL COMMENT '套餐名',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '套餐状态（0正常 1停用）',
  `menu_ids` json NOT NULL COMMENT '关联的菜单编号',
  `del_flag` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '0' COMMENT '删除标志（0存在 2删除）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`package_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_tenant_package`
--

LOCK TABLES `sys_tenant_package` WRITE;
/*!40000 ALTER TABLE `sys_tenant_package` DISABLE KEYS */;
INSERT INTO `sys_tenant_package` VALUES (1,'基础版','0','[1, 4, 15, 16, 17, 18, 7, 30, 31, 32, 33, 8, 38, 39, 40, 41, 9, 49, 50, 51, 52, 11, 34, 35, 36, 37, 2001, 2002, 2003, 2004, 2010, 2011, 2012, 2013, 2015, 2020, 2021, 2022, 2023, 2025, 2026, 2027, 2028, 2030, 2035, 2036, 2037, 2038, 2040, 2041, 2042, 2043, 2045, 2050, 2051, 2052, 2053]','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','基础系统管理 + 消息通知 + 敏感词 + 社交客户端'),(2,'标准版','0','[1, 4, 15, 16, 17, 18, 19, 20, 21, 5, 22, 23, 24, 25, 91, 7, 30, 31, 32, 33, 8, 38, 39, 40, 41, 42, 9, 49, 50, 51, 52, 53, 10, 54, 55, 56, 57, 58, 11, 34, 35, 36, 37, 12, 13, 59, 60, 61, 14, 62, 63, 64, 2, 43, 65, 66, 67, 46, 68, 69, 70, 71, 72, 73, 76, 77, 78, 79, 80, 90, 108, 105, 106, 107, 74, 75, 92, 93, 94, 2110, 2111, 2112, 2113, 9900, 9901, 9902, 9903, 2001, 2002, 2003, 2004, 2010, 2011, 2012, 2013, 2015, 2020, 2021, 2022, 2023, 2025, 2026, 2027, 2028, 2030, 2035, 2036, 2037, 2038, 2040, 2041, 2042, 2043, 2045, 2050, 2051, 2052, 2053, 2000, 2060, 2061, 2062, 2065, 2066, 2067, 2068, 2070, 2071, 2075, 2076, 2100, 2101, 2102, 2103, 2104, 2105, 2106, 2107]','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','全量：系统管理 + 监控 + 业务 + 基础设施 + 工具'),(3,'旗舰版(停用演示)','1','[1, 4, 15]','0','2026-06-25 08:00:00','2026-06-25 08:00:00','admin','admin','已停用的套餐演示');
/*!40000 ALTER TABLE `sys_tenant_package` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_ui_pref`
--

DROP TABLE IF EXISTS `sys_ui_pref`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_ui_pref` (
  `id` int NOT NULL AUTO_INCREMENT COMMENT '主键',
  `user_id` int NOT NULL COMMENT '后台用户ID',
  `pagination` text CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci COMMENT '分页偏好 JSON（{位置key: pageSize}）',
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `remark` varchar(255) COLLATE utf8mb4_unicode_ci NOT NULL DEFAULT '' COMMENT '备注',
  PRIMARY KEY (`id`),
  UNIQUE KEY `uk_sys_ui_pref_user` (`user_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_ui_pref`
--

LOCK TABLES `sys_ui_pref` WRITE;
/*!40000 ALTER TABLE `sys_ui_pref` DISABLE KEYS */;
/*!40000 ALTER TABLE `sys_ui_pref` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_user`
--

DROP TABLE IF EXISTS `sys_user`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_user` (
  `create_time` datetime DEFAULT NULL COMMENT '创建时间',
  `update_time` datetime DEFAULT NULL COMMENT '更新时间',
  `remark` varchar(255) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '备注',
  `user_id` int NOT NULL AUTO_INCREMENT COMMENT '用户ID',
  `user_name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '用户账号',
  `nick_name` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL COMMENT '用户昵称',
  `user_type` varchar(2) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '00' COMMENT '用户类型（00系统用户）',
  `email` varchar(50) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '用户邮箱',
  `phonenumber` varchar(11) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci DEFAULT NULL COMMENT '手机号码',
  `sex` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '用户性别（0男 1女 2未知）',
  `avatar` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '头像地址',
  `password` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '密码',
  `salt` varchar(100) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '盐加密',
  `status` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '帐号状态（0正常 1停用）',
  `del_flag` char(1) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '0' COMMENT '删除标志（0代表存在 2代表删除）',
  `login_ip` varchar(128) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '最后登录IP',
  `login_date` datetime DEFAULT NULL COMMENT '最后登录时间',
  `dept_dept_id` int DEFAULT NULL COMMENT '部门ID',
  `allow_multi_session` tinyint NOT NULL DEFAULT '0',
  `create_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '创建人',
  `update_by` varchar(30) CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci NOT NULL DEFAULT '' COMMENT '更新人',
  `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  PRIMARY KEY (`user_id`) USING BTREE,
  KEY `idx_tenant_id` (`tenant_id`)
) ENGINE=InnoDB AUTO_INCREMENT=7 DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci ROW_FORMAT=DYNAMIC;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_user`
--

LOCK TABLES `sys_user` WRITE;
/*!40000 ALTER TABLE `sys_user` DISABLE KEYS */;
INSERT INTO `sys_user` VALUES ('2021-12-29 16:12:02','2022-01-06 13:42:55','',1,'admin','admin','00','admin@example.com','13800138000','0','','$2b$10$NF3MlxJgNnos3lDAXHFqmugvFuzNW4XygnVGF23e2hab5bPJsWsci','','0','0','',NULL,1,1,'','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','普通角色演示账号',2,'zhangsan','张三','00','zhangsan@example.com','13800138001','0','','$2b$10$ZOTCMyZLGDVNTF073UGfNeT4I2pYC2M4.mHWBAoeQnSWxIVgFwiXe','','0','0','',NULL,4,0,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','普通角色演示账号',3,'lisi','李四','00','lisi@example.com','13800138002','1','','$2b$10$ZOTCMyZLGDVNTF073UGfNeT4I2pYC2M4.mHWBAoeQnSWxIVgFwiXe','','0','0','',NULL,5,0,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','只读角色演示账号',4,'wangwu','王五','00','wangwu@example.com','13800138003','0','','$2b$10$ZOTCMyZLGDVNTF073UGfNeT4I2pYC2M4.mHWBAoeQnSWxIVgFwiXe','','0','0','',NULL,3,0,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','停用账号演示',5,'zhaoliu','赵六','00','zhaoliu@example.com','13800138004','0','','$2b$10$ZOTCMyZLGDVNTF073UGfNeT4I2pYC2M4.mHWBAoeQnSWxIVgFwiXe','','1','0','',NULL,6,0,'admin','',0),('2026-06-23 16:00:00','2026-06-23 16:00:00','备用管理员',6,'sunqi','孙七','00','sunqi@example.com','13800138005','0','','$2b$10$ZOTCMyZLGDVNTF073UGfNeT4I2pYC2M4.mHWBAoeQnSWxIVgFwiXe','','0','0','',NULL,1,0,'admin','',0);
/*!40000 ALTER TABLE `sys_user` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_user_post`
--

DROP TABLE IF EXISTS `sys_user_post`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_user_post` (
  `user_id` int NOT NULL,
  `post_id` int NOT NULL,
  PRIMARY KEY (`user_id`,`post_id`),
  KEY `idx_user_id` (`user_id`),
  KEY `idx_post_id` (`post_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_user_post`
--

LOCK TABLES `sys_user_post` WRITE;
/*!40000 ALTER TABLE `sys_user_post` DISABLE KEYS */;
INSERT INTO `sys_user_post` VALUES (1,1),(2,2),(3,4),(4,3),(5,4),(6,2);
/*!40000 ALTER TABLE `sys_user_post` ENABLE KEYS */;
UNLOCK TABLES;

--
-- Table structure for table `sys_user_role`
--

DROP TABLE IF EXISTS `sys_user_role`;
/*!40101 SET @saved_cs_client     = @@character_set_client */;
/*!50503 SET character_set_client = utf8mb4 */;
CREATE TABLE `sys_user_role` (
  `user_id` int NOT NULL,
  `role_id` int NOT NULL,
  PRIMARY KEY (`user_id`,`role_id`),
  KEY `idx_user_id` (`user_id`),
  KEY `idx_role_id` (`role_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
/*!40101 SET character_set_client = @saved_cs_client */;

--
-- Dumping data for table `sys_user_role`
--

LOCK TABLES `sys_user_role` WRITE;
/*!40000 ALTER TABLE `sys_user_role` DISABLE KEYS */;
INSERT INTO `sys_user_role` VALUES (1,1),(2,2),(3,2),(4,3),(5,2),(6,1);
/*!40000 ALTER TABLE `sys_user_role` ENABLE KEYS */;
UNLOCK TABLES;
-- 代理池按租户隔离；上面的演示种子统一归系统租户 0。
-- 本段属于全量初始化，随建表和种子一次执行，不用于运行时迁移。
ALTER TABLE `biz_proxy`
  ADD COLUMN `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  ADD KEY `idx_proxy_tenant` (`tenant_id`,`id`);
ALTER TABLE `biz_proxy_group`
  ADD COLUMN `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  ADD KEY `idx_proxy_group_tenant` (`tenant_id`,`sort`,`id`);
ALTER TABLE `biz_proxy_group_rel`
  ADD COLUMN `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  ADD KEY `idx_proxy_group_rel_tenant` (`tenant_id`,`proxy_id`);
ALTER TABLE `biz_proxy_config`
  ADD COLUMN `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  DROP INDEX `uk_config_key`,
  ADD UNIQUE KEY `uk_config_key` (`tenant_id`,`config_key`);
ALTER TABLE `biz_tls_fingerprint_profile`
  ADD COLUMN `tenant_id` int NOT NULL DEFAULT '0' COMMENT '租户编号',
  ADD KEY `idx_tls_profile_tenant` (`tenant_id`,`id`);
/*!40103 SET TIME_ZONE=@OLD_TIME_ZONE */;

/*!40101 SET SQL_MODE=@OLD_SQL_MODE */;
/*!40014 SET FOREIGN_KEY_CHECKS=@OLD_FOREIGN_KEY_CHECKS */;
/*!40014 SET UNIQUE_CHECKS=@OLD_UNIQUE_CHECKS */;
/*!40101 SET CHARACTER_SET_CLIENT=@OLD_CHARACTER_SET_CLIENT */;
/*!40101 SET CHARACTER_SET_RESULTS=@OLD_CHARACTER_SET_RESULTS */;
/*!40101 SET COLLATION_CONNECTION=@OLD_COLLATION_CONNECTION */;
/*!40111 SET SQL_NOTES=@OLD_SQL_NOTES */;


-- API access/error observability.
-- API 访问监控配置独立存储,与 Relay 无依赖;主键固定为 1.
CREATE TABLE IF NOT EXISTS `mon_api_access_config` (
  `id` TINYINT UNSIGNED NOT NULL,
  `value` TEXT NOT NULL,
  `create_time` DATETIME NULL,
  `update_time` DATETIME NULL,
  `create_by` VARCHAR(30) NOT NULL DEFAULT '',
  `update_by` VARCHAR(30) NOT NULL DEFAULT '',
  `remark` VARCHAR(255) NOT NULL DEFAULT '',
  PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

-- 日志监控归属系统监控目录;权限与历史日志入口相互独立.
INSERT INTO `sys_menu` (`menu_name`,`order_num`,`path`,`component`,`menu_type`,`perms`,`icon`,`parent_menu_id`,`mpath`,`create_time`,`update_time`)
SELECT 'API 访问日志',35,'api_access','monitor/api_access/index','C','monitor:api_access:list','log',`parent_menu_id`,'',UTC_TIMESTAMP(),UTC_TIMESTAMP()
FROM (SELECT `menu_id` AS `parent_menu_id` FROM `sys_menu` WHERE `menu_type`='M' AND `path`='monitor' ORDER BY `menu_id` LIMIT 1) AS `monitor_parent`
WHERE NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `component`='monitor/api_access/index');
UPDATE `sys_menu` AS `child` LEFT JOIN `sys_menu` AS `parent` ON `parent`.`menu_id`=`child`.`parent_menu_id`
SET `child`.`mpath`=CONCAT(COALESCE(`parent`.`mpath`,''),`child`.`menu_id`,'.')
WHERE `child`.`component`='monitor/api_access/index' AND `child`.`mpath`='';
INSERT INTO `sys_menu` (`menu_name`,`order_num`,`path`,`menu_type`,`perms`,`parent_menu_id`,`mpath`,`create_time`,`update_time`)
SELECT 'API 访问日志管理',1,'','F','monitor:api_access:edit',`menu_id`,'',UTC_TIMESTAMP(),UTC_TIMESTAMP() FROM `sys_menu` AS `page`
WHERE `component`='monitor/api_access/index' AND NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `perms`='monitor:api_access:edit');
UPDATE `sys_menu` AS `child` JOIN `sys_menu` AS `parent` ON `parent`.`menu_id`=`child`.`parent_menu_id`
SET `child`.`mpath`=CONCAT(`parent`.`mpath`,`child`.`menu_id`,'.') WHERE `child`.`perms`='monitor:api_access:edit' AND `child`.`mpath`='';
INSERT INTO `sys_menu` (`menu_name`,`order_num`,`path`,`component`,`menu_type`,`perms`,`icon`,`parent_menu_id`,`mpath`,`create_time`,`update_time`)
SELECT '错误日志',36,'observability_errors','monitor/observability_errors/index','C','monitor:errors:list','log',`parent_menu_id`,'',UTC_TIMESTAMP(),UTC_TIMESTAMP()
FROM (SELECT `menu_id` AS `parent_menu_id` FROM `sys_menu` WHERE `menu_type`='M' AND `path`='monitor' ORDER BY `menu_id` LIMIT 1) AS `monitor_parent`
WHERE NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `component`='monitor/observability_errors/index');
UPDATE `sys_menu` AS `child` LEFT JOIN `sys_menu` AS `parent` ON `parent`.`menu_id`=`child`.`parent_menu_id`
SET `child`.`mpath`=CONCAT(COALESCE(`parent`.`mpath`,''),`child`.`menu_id`,'.')
WHERE `child`.`component`='monitor/observability_errors/index' AND `child`.`mpath`='';
INSERT INTO `sys_menu` (`menu_name`,`order_num`,`path`,`menu_type`,`perms`,`parent_menu_id`,`mpath`,`create_time`,`update_time`)
SELECT '错误日志管理',1,'','F','monitor:errors:edit',`menu_id`,'',UTC_TIMESTAMP(),UTC_TIMESTAMP() FROM `sys_menu` AS `page`
WHERE `component`='monitor/observability_errors/index' AND NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `perms`='monitor:errors:edit');
UPDATE `sys_menu` AS `child` JOIN `sys_menu` AS `parent` ON `parent`.`menu_id`=`child`.`parent_menu_id`
SET `child`.`mpath`=CONCAT(`parent`.`mpath`,`child`.`menu_id`,'.') WHERE `child`.`perms`='monitor:errors:edit' AND `child`.`mpath`='';

-- Browser performance configuration and durable alert state are platform-only, not tenant business data.
CREATE TABLE IF NOT EXISTS `mon_frontend_config` (
 `id` tinyint unsigned NOT NULL,
 `config` json NOT NULL,
 `create_time` datetime DEFAULT NULL COMMENT '创建时间',
 `update_time` datetime DEFAULT NULL COMMENT '更新时间',
 `create_by` varchar(30) NOT NULL DEFAULT '' COMMENT '创建人',
 `update_by` varchar(30) NOT NULL DEFAULT '' COMMENT '更新人',
 `remark` varchar(255) NOT NULL DEFAULT '' COMMENT '备注',
 PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
CREATE TABLE IF NOT EXISTS `mon_frontend_alert` (
 `id` varchar(32) NOT NULL,
 `state` varchar(16) NOT NULL,
 `payload` json NOT NULL,
 `updated_at` datetime NOT NULL,
 PRIMARY KEY (`id`),
 KEY `idx_frontend_alert_updated` (`updated_at`,`id`),
 KEY `idx_frontend_alert_state_updated` (`state`,`updated_at`,`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;
INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`path`,`component`,`is_frame`,`menu_type`,`visible`,`status`,`perms`,`icon`,`create_by`,`create_time`,`remark`)
SELECT '前端性能',2,15,'/admin/frontend_performance','monitor/frontend_performance/index',1,'C','0','0','monitor:frontend:list','lucide:activity','system',UTC_TIMESTAMP(),'平台前端性能监控'
WHERE NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `perms`='monitor:frontend:list');
UPDATE `sys_menu` SET `mpath`=CONCAT('2.',`menu_id`,'.') WHERE `perms`='monitor:frontend:list';
INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`path`,`component`,`is_frame`,`menu_type`,`visible`,`status`,`perms`,`icon`,`create_by`,`create_time`)
SELECT '配置前端监控',`parent`.`menu_id`,1,'','',1,'F','0','0','monitor:frontend:edit','#','system',UTC_TIMESTAMP()
FROM `sys_menu` AS `parent` WHERE `parent`.`perms`='monitor:frontend:list'
AND NOT EXISTS (SELECT 1 FROM `sys_menu` WHERE `perms`='monitor:frontend:edit') LIMIT 1;
UPDATE `sys_menu` SET `mpath`=CONCAT('2.',`parent_menu_id`,'.',`menu_id`,'.') WHERE `perms`='monitor:frontend:edit';

