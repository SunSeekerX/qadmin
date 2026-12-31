package com.qadmin.modules.monitor.frontend;

import com.baomidou.mybatisplus.annotation.DbType;
import com.baomidou.mybatisplus.extension.plugins.MybatisPlusInterceptor;
import com.baomidou.mybatisplus.extension.plugins.inner.PaginationInnerInterceptor;
import com.baomidou.mybatisplus.extension.spring.MybatisSqlSessionFactoryBean;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.modules.monitor.frontend.mapper.*;
import com.sun.net.httpserver.HttpServer;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.*;
import java.util.concurrent.Executors;
import javax.sql.DataSource;
import org.mybatis.spring.SqlSessionTemplate;
import org.springframework.data.redis.connection.RedisStandaloneConfiguration;
import org.springframework.data.redis.connection.lettuce.LettuceConnectionFactory;
import org.springframework.data.redis.core.StringRedisTemplate;
import org.springframework.jdbc.datasource.DriverManagerDataSource;
import org.springframework.test.web.servlet.MockMvc;
import org.springframework.test.web.servlet.request.MockMvcRequestBuilders;
import org.springframework.test.web.servlet.setup.MockMvcBuilders;
import org.springframework.web.servlet.HandlerInterceptor;
import org.springframework.web.method.HandlerMethod;
import jakarta.servlet.http.*;

/** Task-owned real storage + actual controller/filter fixture. Only session identity replaces JWT. */
public class FrontendLiveFixture {
  static String env(String name,String fallback){return System.getenv().getOrDefault(name,fallback);}
  static Object invoke(Object target,String name,Object... args)throws Exception{for(var method:target.getClass().getMethods())if(method.getName().equals(name)&&method.getParameterCount()==args.length){try{return method.invoke(target,args);}catch(java.lang.reflect.InvocationTargetException e){if(e.getCause() instanceof Exception cause)throw cause;throw e;}}throw new IllegalArgumentException(name);}
  static Object make(String name,Object... args)throws Exception{for(var c:Class.forName(name).getConstructors())if(c.getParameterCount()==args.length)return c.newInstance(args);throw new IllegalArgumentException(name);}
  public static void main(String[] args)throws Exception{
    boolean kotlin=FrontendLiveFixture.class.getClassLoader().getResource("com/qadmin/config/AppProps.class")!=null;
    ObjectMapper mapper=new ObjectMapper().findAndRegisterModules();
    DriverManagerDataSource data=new DriverManagerDataSource("jdbc:mysql://"+env("DB_HOST","127.0.0.1")+":"+env("DB_PORT","3306")+"/"+env("DB_DATABASE","")+"?serverTimezone=UTC&useSSL=false&allowPublicKeyRetrieval=true",env("DB_USER","root"),env("DB_PASSWORD","root"));
    if(!env("DB_DATABASE","").startsWith("frontend_fixture_"))throw new IllegalArgumentException("Task-owned database required");
    MybatisSqlSessionFactoryBean factory=new MybatisSqlSessionFactoryBean();factory.setDataSource(data);MybatisPlusInterceptor plugin=new MybatisPlusInterceptor();plugin.addInnerInterceptor(new PaginationInnerInterceptor(DbType.MYSQL));factory.setPlugins(plugin);var sf=factory.getObject();sf.getConfiguration().addMapper(FrontendConfigMapper.class);sf.getConfiguration().addMapper(FrontendAlertMapper.class);SqlSessionTemplate sql=new SqlSessionTemplate(sf);FrontendStore store=new FrontendStore(sql.getMapper(FrontendConfigMapper.class),sql.getMapper(FrontendAlertMapper.class),mapper);
    RedisStandaloneConfiguration rc=new RedisStandaloneConfiguration(env("REDIS_HOST","127.0.0.1"),Integer.parseInt(env("REDIS_PORT","6379")));rc.setDatabase(Integer.parseInt(env("REDIS_DB","0")));LettuceConnectionFactory connection=new LettuceConnectionFactory(rc);connection.afterPropertiesSet();connection.start();StringRedisTemplate redis=new StringRedisTemplate(connection);redis.afterPropertiesSet();
    Object props,ch,service,controller,filter,advice,errors;
    if(kotlin){
      Object chp=make("com.qadmin.config.AppProps$ClickHouseProps",env("CLICKHOUSE_URL",""),env("CLICKHOUSE_USER","default"),env("CLICKHOUSE_PASSWORD","root"),env("CLICKHOUSE_DATABASE",""),"");
      props=make("com.qadmin.config.AppProps","development","/api-jvm",false,false,".","fixture-secret",3600L,"qadmin-dev-field-key",false,"",false,"zh-CN","",false,chp,0L,604800L);
      ch=make("com.qadmin.shared.ClickHouseClient",props,mapper);invoke(ch,"onReady");service=make("com.qadmin.modules.monitor.frontend.FrontendService",mapper,ch,store,redis,props);
      controller=make("com.qadmin.modules.monitor.frontend.FrontendController",service,redis,mapper);filter=make("com.qadmin.modules.monitor.frontend.FrontendFilter",service,props,mapper);advice=make("com.qadmin.common.ResponseWrapAdvice");errors=make("com.qadmin.common.GlobalExceptionHandler");
    }else{
      props=make("com.qadmin.config.AppProperties");invoke(props,"setApiPrefix","/api-jvm");invoke(props,"setClickhouseUrl",env("CLICKHOUSE_URL",""));invoke(props,"setClickhouseUser",env("CLICKHOUSE_USER","default"));invoke(props,"setClickhousePassword",env("CLICKHOUSE_PASSWORD","root"));invoke(props,"setClickhouseDatabase",env("CLICKHOUSE_DATABASE",""));
      ch=make("com.qadmin.shared.ClickHouseService",props,mapper);invoke(ch,"init");service=make("com.qadmin.modules.monitor.frontend.FrontendService",mapper,ch,store,redis,props);controller=make("com.qadmin.modules.monitor.frontend.FrontendController",service);filter=make("com.qadmin.modules.monitor.frontend.FrontendFilter",service,props,mapper);advice=make("com.qadmin.common.GlobalResponseAdvice",make("com.qadmin.common.FlatResponse",mapper));errors=make("com.qadmin.common.GlobalExceptionHandler",make("com.qadmin.common.FlatResponse",mapper));
    }
    FrontendEngine engine=kotlin?(FrontendEngine)invoke(service,"getEngine"):(FrontendEngine)service.getClass().getField("engine").get(service);
    // Register the actual production @Scheduled method, including its lifecycle cleanup.
    var taskScheduler=new org.springframework.scheduling.concurrent.ThreadPoolTaskScheduler();taskScheduler.setPoolSize(1);taskScheduler.setThreadNamePrefix("frontend-fixture-");taskScheduler.initialize();
    var scheduler=new org.springframework.scheduling.annotation.ScheduledAnnotationBeanPostProcessor();scheduler.setScheduler(taskScheduler);scheduler.postProcessAfterInitialization(service,"frontendService");scheduler.afterSingletonsInstantiated();
    Object permissionAspect=kotlin?make("com.qadmin.security.PermissionAspect",redis,mapper):null;
    HandlerInterceptor identity=new HandlerInterceptor(){
      public boolean preHandle(HttpServletRequest request,HttpServletResponse response,Object handler)throws Exception{
        String token=Objects.requireNonNullElse(request.getHeader("Authorization"),"").replace("Bearer ","");int tid=token.equals("fixture-tenant")?9:0;
        if(!Set.of("fixture-admin","fixture-read","fixture-none","fixture-tenant").contains(token)){response.setStatus(401);return false;}
        List<String> permissions=token.equals("fixture-none")?List.of():token.equals("fixture-read")?List.of("monitor:frontend:list"):List.of("monitor:frontend:list","monitor:frontend:edit");
        if(kotlin){
          Object user=make("com.qadmin.common.LoginUser",2,tid,"fixture",token,"fixture",0L,0L,0L);Object holder=Class.forName("com.qadmin.common.UserContext").getField("INSTANCE").get(null);invoke(holder,"set",user);
          redis.opsForValue().set("qadmin:admin:permissions:2",mapper.writeValueAsString(permissions));redis.opsForValue().set("qadmin:admin:role_keys:2","[]");
          if(handler instanceof HandlerMethod hm){var annotation=hm.getMethod().getAnnotation((Class<java.lang.annotation.Annotation>)Class.forName("com.qadmin.common.RequiresPermissions"));if(annotation!=null)invoke(permissionAspect,"checkPermissions",annotation);}
        }else{
          invoke(props,"setJwtSecret","fixture-secret");Object jwt=make("com.qadmin.shared.JwtUtil",props);
          String signed=(String)invoke(jwt,"sign",2,1,"fixture",tid,3600L);
          redis.opsForValue().set("qadmin:admin:token:2",signed);redis.opsForValue().set("qadmin:admin:version:2","1");redis.opsForValue().set("qadmin:admin:name:2","fixture");redis.opsForValue().set("qadmin:admin:permissions:2",mapper.writeValueAsString(permissions));redis.opsForValue().set("qadmin:admin:role_keys:2","[]");
          Object auth=make("com.qadmin.common.AuthInterceptor",jwt,make("com.qadmin.shared.RedisService",redis),mapper);
          HttpServletRequest wrapped=new HttpServletRequestWrapper(request){@Override public String getHeader(String name){return name.equalsIgnoreCase("Authorization")?"Bearer "+signed:super.getHeader(name);}};
          return (Boolean)invoke(auth,"preHandle",wrapped,response,handler);
        }
        return true;
      }
      public void afterCompletion(HttpServletRequest r,HttpServletResponse s,Object h,Exception e)throws Exception{if(kotlin)invoke(Class.forName("com.qadmin.common.UserContext").getField("INSTANCE").get(null),"clear");else Class.forName("com.qadmin.common.AuthHolder").getMethod("clear").invoke(null);}
    };
    MockMvc mvc=MockMvcBuilders.standaloneSetup(controller).setControllerAdvice(advice,errors,make("com.qadmin.modules.monitor.frontend.FrontendExceptionAdvice")).addInterceptors(identity).build();
    HttpServer server=HttpServer.create(new InetSocketAddress("127.0.0.1",Integer.parseInt(env("FRONTEND_FIXTURE_PORT","0"))),0);server.setExecutor(Executors.newVirtualThreadPerTaskExecutor());
    server.createContext("/",exchange->{try{String path=exchange.getRequestURI().getPath();if(path.endsWith("/fixture/ready")){byte[] b="{\"code\":200}".getBytes();exchange.sendResponseHeaders(200,b.length);exchange.getResponseBody().write(b);return;}if(path.endsWith("/fixture/maintain")){engine.maintain();byte[] b="{\"code\":200}".getBytes();exchange.sendResponseHeaders(200,b.length);exchange.getResponseBody().write(b);return;}
      var request=MockMvcRequestBuilders.request(org.springframework.http.HttpMethod.valueOf(exchange.getRequestMethod()),URI.create(path.replaceFirst("^/api-jvm","")+(exchange.getRequestURI().getRawQuery()==null?"":"?"+exchange.getRequestURI().getRawQuery())));exchange.getRequestHeaders().forEach((key,values)->request.header(key,values.toArray()));request.content(exchange.getRequestBody().readNBytes(65537));
      if(exchange.getRequestMethod().equals("POST")||exchange.getRequestMethod().equals("OPTIONS")){
        var servlet=request.buildRequest(new org.springframework.mock.web.MockServletContext());servlet.setRequestURI("/api-jvm"+servlet.getRequestURI());var response=new org.springframework.mock.web.MockHttpServletResponse();((jakarta.servlet.Filter)filter).doFilter(servlet,response,(r,s)->{});byte[] b=response.getContentAsByteArray();for(String key:response.getHeaderNames())exchange.getResponseHeaders().put(key,new ArrayList<>(response.getHeaders(key)));exchange.sendResponseHeaders(response.getStatus(),response.getStatus()==204?-1:b.length);if(response.getStatus()!=204)exchange.getResponseBody().write(b);
      }else{var result=mvc.perform(request).andReturn().getResponse();byte[] b=result.getContentAsByteArray();for(String key:result.getHeaderNames())exchange.getResponseHeaders().put(key,new ArrayList<>(result.getHeaders(key)));exchange.sendResponseHeaders(result.getStatus(),b.length);exchange.getResponseBody().write(b);}
    }catch(Exception error){error.printStackTrace();byte[] b="{\"code\":500}".getBytes(StandardCharsets.UTF_8);exchange.sendResponseHeaders(500,b.length);exchange.getResponseBody().write(b);}finally{exchange.close();}});
    server.start();Runtime.getRuntime().addShutdownHook(new Thread(()->{server.stop(0);scheduler.destroy();taskScheduler.shutdown();connection.destroy();}));System.out.println("FRONTEND_FIXTURE_READY "+server.getAddress().getPort());
  }
}
