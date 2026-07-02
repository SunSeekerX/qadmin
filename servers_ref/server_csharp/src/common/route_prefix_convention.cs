using Microsoft.AspNetCore.Mvc.ApplicationModels;
using Microsoft.AspNetCore.Mvc.Routing;

namespace QAdmin.Common;

// 给所有控制器路由统一加全局 API 前缀（/api-cs），控制器内只写 system/user 等相对路由。
public sealed class GlobalRoutePrefixConvention : IApplicationModelConvention
{
    private readonly AttributeRouteModel _prefix;

    public GlobalRoutePrefixConvention(string prefix)
        => _prefix = new AttributeRouteModel(new Microsoft.AspNetCore.Mvc.RouteAttribute(prefix.TrimStart('/')));

    public void Apply(ApplicationModel application)
    {
        foreach (var controller in application.Controllers)
        {
            foreach (var selector in controller.Selectors)
            {
                selector.AttributeRouteModel = selector.AttributeRouteModel != null
                    ? AttributeRouteModel.CombineAttributeRouteModel(_prefix, selector.AttributeRouteModel)
                    : _prefix;
            }
        }
    }
}
