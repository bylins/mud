return function(ctx)
  local ch = ctx.caster
  if ch == nil then
    return true
  end

  -- sky values: 0 = cloudless, 1 = cloudy, 2 = raining, 3 = lightning (see gameplay/mechanics/weather.h)
  local sky = ctx:resolveSkyArgument(ctx.argument)
  if sky == nil then
    ctx:sendSpellMessage("kNoTarget", ch)
    return true
  end

  local sky_info = nil
  local sky_type = 0

  if sky == 0 then
    sky_info = "Небо покрылось облаками."
  elseif sky == 1 then
    sky_info = "Небо покрылось тяжелыми тучами."
  elseif sky == 2 then
    local month = ctx:currentMonth()
    if month >= 5 and month <= 10 then
      sky_info = "Начался проливной дождь."
      sky_type = ctx:rollPrecipitation("kWeatherLightrain", 0, 50, 50)
    elseif month >= 12 or month <= 2 then
      sky_info = "Повалил снег."
      sky_type = ctx:rollPrecipitation("kWeatherLightsnow", 0, 50, 50)
    elseif month == 3 or month == 11 then
      if ctx:currentTemperature() > 2 then
        sky_info = "Начался проливной дождь."
        sky_type = ctx:rollPrecipitation("kWeatherLightrain", 0, 50, 50)
      else
        sky_info = "Повалил снег."
        sky_type = ctx:rollPrecipitation("kWeatherLightsnow", 0, 50, 50)
      end
    end
  elseif sky == 3 then
    sky_info = "На небе не осталось ни единого облачка."
  end

  if sky_info ~= nil then
    local duration = math.max(math.floor(ch:level() / 8), 2)
    ctx:applyZoneWeather(sky, sky_type, duration, sky_info)
  end
  return true
end
